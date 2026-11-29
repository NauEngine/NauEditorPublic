// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau_file_operations.hpp"
#include "nau_project_browser_file_system_model.hpp"
#include "nau_widget_utility.hpp"
#include "nau_log.hpp"

#include <QApplication>
#include <QRegularExpression>
#include <QClipboard>
#include <QMimeData>
#include <QUrl>
#include <QDirIterator>
#include <QSaveFile>

#include <algorithm>
#include <vector>

#include <utility>

// ** NauFileTransaction
// Remembers done steps to undo them in reverse order if a next one fails.

namespace
{
    QString resolveSourcePath(const QString& meta, const QString& source)
    {
        return QDir::cleanPath(QFileInfo{meta}.absoluteDir().absoluteFilePath(source));
    }

    bool pathInside(const QString& directory, const QString& path)
    {
#ifdef Q_OS_WIN
        constexpr auto sensitivity = Qt::CaseInsensitive;
#else
        constexpr auto sensitivity = Qt::CaseSensitive;
#endif
        const QString base = QDir::cleanPath(QFileInfo{directory}.absoluteFilePath());
        const QString item = QDir::cleanPath(QFileInfo{path}.absoluteFilePath());
        return item.compare(base, sensitivity) == 0
            || item.startsWith(base + QLatin1Char('/'), sensitivity);
    }

    class NauFileTransaction
    {
        static bool move(const QString& src, const QString& dst)
        {
            if (QFile::rename(src, dst)) return true;
            if (!QFileInfo{src}.isFile() || QFileInfo::exists(dst) || !QFile::copy(src, dst)) return false;
            if (QFile::remove(src)) return true;
            if (!QFile::remove(dst)) {
                NED_ERROR("Failed to remove incomplete move destination {}", dst.toUtf8().constData());
            }
            return false;
        }

    public:
        // Directory contents are moved as individual files, not by renaming the directory
        bool moveFile(const QString& src, const QString& dst)
        {
            if (!move(src, dst)) {
                NED_ERROR("Failed to move {} to {}", src.toUtf8().constData(), dst.toUtf8().constData());
                return false;
            }

            m_steps.push_back({StepType::Moved, src, dst});
            return true;
        }

        bool copyFile(const QString& src, const QString& dst)
        {
            if (!QFile::copy(src, dst)) {
                NED_ERROR("Failed to copy {} to {}", src.toUtf8().constData(), dst.toUtf8().constData());
                return false;
            }

            m_steps.push_back({StepType::FileCreated, QString(), dst});
            return true;
        }

        bool copyDirectory(const QString& src, const QString& dst)
        {
            const NauDir srcDir(src);
            if (!srcDir.exists() || !NauDir().mkdir(dst)) return false;
            m_steps.push_back({StepType::DirCreated, QString(), dst});

            const NauDir dstDir = dst;
            for (const QString& dirEntry : srcDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
                if (!copyDirectory(srcDir.absoluteFilePath(dirEntry), dstDir.absoluteFilePath(dirEntry))) return false;
            }

            for (const QString& fileEntry : srcDir.entryList(QDir::Files | QDir::Hidden | QDir::System)) {
                if (!copyFile(srcDir.absoluteFilePath(fileEntry), dstDir.absoluteFilePath(fileEntry))) return false;
            }

            return true;
        }

        bool moveDirectory(const QString& src, const QString& dst)
        {
            const NauDir srcDir(src);
            if (!srcDir.exists() || QFileInfo::exists(dst)) return false;

            if (!QFileInfo::exists(dst)) {
                if (!NauDir().mkdir(dst)) return false;
                m_steps.push_back({StepType::DirCreated, QString(), dst});
            }

            const NauDir dstDir = dst;
            for (const QString& dirEntry : srcDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
                if (!moveDirectory(srcDir.absoluteFilePath(dirEntry), dstDir.absoluteFilePath(dirEntry))) return false;
            }

            for (const QString& fileEntry : srcDir.entryList(QDir::Files | QDir::Hidden | QDir::System)) {
                if (!moveFile(srcDir.absoluteFilePath(fileEntry), dstDir.absoluteFilePath(fileEntry))) return false;
            }

            if (!NauDir().rmdir(src)) {
                NED_ERROR("Failed to remove directory {}", src.toUtf8().constData());
                return false;
            }

            m_steps.push_back({StepType::DirRemoved, src, QString()});
            return true;
        }

        bool moveToTrash(const QString& path)
        {
            if (!QFileInfo::exists(path)) {
                NED_WARNING("Unable to move to trash {}: path doesn't exist", path.toUtf8().constData());
                return false;
            }

            // Directories are moved with their content at once. Moving the content item by item
            // creates a separate trash entry for each subdirectory and leaves a partially removed tree on failure.
            // Note that Qt reports success without moving anything if Windows declines the operation,
            // e.g. when the directory is watched by QFileSystemWatcher. So make sure the path has really gone.
            QString pathInTrash;
            if (!QFile::moveToTrash(path, &pathInTrash) || QFileInfo::exists(path)) {
                NED_ERROR("Failed to move to trash {}", path.toUtf8().constData());
                return false;
            }

            m_steps.push_back({StepType::Moved, path, pathInTrash});
            return true;
        }

        void rollback()
        {
            for (auto step = m_steps.crbegin(); step != m_steps.crend(); ++step) {
                bool result = false;
                switch (step->type)
                {
                case StepType::Moved: result = move(step->to, step->from); break;
                case StepType::FileCreated: result = QFile::remove(step->to); break;
                case StepType::DirCreated: result = NauDir().rmdir(step->to); break;
                case StepType::DirRemoved: result = NauDir().mkdir(step->from); break;
                }

                if (!result) {
                    NED_ERROR("Failed to undo file operation. From: \"{}\", to: \"{}\"",
                        step->from.toUtf8().constData(), step->to.toUtf8().constData());
                }
            }

            m_steps.clear();
        }

    private:
        enum class StepType
        {
            Moved,
            FileCreated,
            DirCreated,
            DirRemoved,
        };

        struct Step
        {
            StepType type;
            QString from;
            QString to;
        };

        std::vector<Step> m_steps;
    };
}


// ** NauFileOperations

NauFileOperations::AssetMetaOperations NauFileOperations::m_assetMetaOperations;

void NauFileOperations::setAssetMetaOperations(AssetMetaOperations operations)
{
    m_assetMetaOperations = std::move(operations);
}

void NauFileOperations::copyToClipboard(const QModelIndexList& indexes)
{
    auto mimeData = prepareCopyCut(indexes);
    if (!mimeData) return;

    mimeData->setData(cutOperationMimeType(), copyDropEffectData());
    QApplication::clipboard()->setMimeData(mimeData);
}

void NauFileOperations::cutToClipboard(const QModelIndexList& indexes)
{
    auto mimeData = prepareCopyCut(indexes);
    if (!mimeData) return;

    // Asset meta file refers to its source by relative path, so the source has to be moved too.
    // Sources go first: a meta file must not appear in a new place until its source is there.
    QList<QUrl> sourceUrls;
    for (const QUrl& url : mimeData->urls()) {
        const QString sourcePath = assetSourcePath(url.toLocalFile());
        if (!sourcePath.isEmpty() && !sourceUrls.contains(QUrl::fromLocalFile(sourcePath))) {
            sourceUrls.append(QUrl::fromLocalFile(sourcePath));
        }
    }
    mimeData->setUrls(sourceUrls + mimeData->urls());

    mimeData->setData(cutOperationMimeType(), cutDropEffectData());
    QApplication::clipboard()->setMimeData(mimeData);
}

bool NauFileOperations::pasteFromClipboard(const QModelIndex& parent)
{
    auto clipboard = QApplication::clipboard();
    auto mimeData = clipboard->mimeData();
    if (!mimeData || !mimeData->hasUrls()) return true;

    const bool cutting = mimeData->data(cutOperationMimeType()) == cutDropEffectData();
    const QString path = parent.data(NauProjectBrowserFileSystemModel::FilePathRole).toString();
    const QFileInfo fi{path};
    const NauDir dstPath =  fi.isDir() ? path : fi.absolutePath();

    QStringList srcPaths;
    for (const auto& url : mimeData->urls()) {
        srcPaths << url.toLocalFile();
    }

    const bool result = cutting
        ? movePaths(srcPaths, dstPath.absolutePath())
        : copyPaths(srcPaths, dstPath.absolutePath());

    if (result && cutting) {
        clipboard->clear();
    }
    return result;
}

bool NauFileOperations::duplicate(const QModelIndexList& indexes)
{
    bool result = true;

    for (const auto& index : indexes) {
        const QString srcPath = index.data(NauProjectBrowserFileSystemModel::FilePathRole).toString();

        if (!copyPaths({srcPath}, QFileInfo{srcPath}.absolutePath())) {
            NED_ERROR("Failed to duplicate {}", srcPath.toUtf8().constData());
            result = false;
        } else {
            NED_TRACE("Duplicated {}", srcPath.toUtf8().constData());
        }
    }

    return result;
}

bool NauFileOperations::renameAsset(const QString& path, const QString& newName)
{
    static const auto assetMetaFileExtension = QStringLiteral(".nausd");

    if (!isAssetMetaFile(newName) || QDir::toNativeSeparators(newName).contains(QDir::separator())) {
        NED_WARNING("Unable to rename {} to {}: asset name must be a file name with {} extension",
            path.toUtf8().constData(), newName.toUtf8().constData(), assetMetaFileExtension.toUtf8().constData());
        return false;
    }

    const QString newPath = QFileInfo{path}.absoluteDir().absoluteFilePath(newName);
    if (QFileInfo::exists(newPath) && QFileInfo{newPath} != QFileInfo{path}) {
        NED_WARNING("Unable to rename asset: destination {} already exists", newPath.toUtf8().constData());
        return false;
    }
    NauFileTransaction transaction;

    const QString sourcePath = assetSourcePath(path);
    if (sourcePath.isEmpty()) {
        return transaction.moveFile(path, newPath);
    }

    const QFileInfo sourceInfo{sourcePath};
    if (QFileInfo{sourceInfo.absolutePath()} != QFileInfo{QFileInfo{path}.absolutePath()}) {
        NED_WARNING("Unable to rename {}: its source is in another directory", path.toUtf8().constData());
        return false;
    }

    const QString newSourceName = newName.chopped(assetMetaFileExtension.size());
    const QString newSourcePath = sourceInfo.absoluteDir().absoluteFilePath(newSourceName);
    if (QFileInfo::exists(newSourcePath) && QFileInfo{newSourcePath} != sourceInfo) {
        NED_WARNING("Unable to rename asset: destination {} already exists", newSourcePath.toUtf8().constData());
        return false;
    }

    if (!assetsSharingSource(path).isEmpty()) {
        NED_WARNING("Unable to rename {}: its source is shared with other assets", path.toUtf8().constData());
        return false;
    }

    if (QFileInfo{newSourceName}.suffix().compare(sourceInfo.suffix(), Qt::CaseInsensitive) != 0) {
        NED_WARNING("Unable to rename {} to {}: extension of the source file {} must stay the same",
            path.toUtf8().constData(), newName.toUtf8().constData(), sourceInfo.fileName().toUtf8().constData());
        return false;
    }

    if (!m_assetMetaOperations.setSource) return false;
    QByteArray originalMeta;
    {
        QFile meta(path);
        if (!meta.open(QIODevice::ReadOnly)) return false;
        originalMeta = meta.readAll();
        if (meta.error() != QFileDevice::NoError) return false;
    }

    if (!transaction.moveFile(sourcePath, newSourcePath)
        || !transaction.moveFile(path, newPath)) {
        transaction.rollback();
        return false;
    }

    const bool result = m_assetMetaOperations.setSource(newPath, newSourceName);

    if (!result) {
        // A processor may fail after writing some of the meta file.
        QSaveFile meta(newPath);
        if (!meta.open(QIODevice::WriteOnly)
            || meta.write(originalMeta) != originalMeta.size() || !meta.commit()) {
            NED_ERROR("Failed to restore meta file {}", newPath.toUtf8().constData());
        }
        transaction.rollback();
    }

    return result;
}

bool NauFileOperations::copyPaths(const QStringList& srcPaths, const QString& dstDir)
{
    static const auto assetMetaFileExtension = QStringLiteral(".nausd");

    const NauDir dstPath = dstDir;
    NauFileTransaction transaction;
    QStringList newMetaFiles;

    const auto copyPath = [&](const QString& srcPath) {
        const QFileInfo srcInfo{srcPath};

        if (srcInfo.isDir()) {
            if (pathInside(srcInfo.absoluteFilePath(), dstPath.absolutePath())) {
                NED_WARNING("Unable to copy {} to itself or its own subdirectory {}", srcPath.toUtf8().constData(),
                    dstPath.absolutePath().toUtf8().constData());
                return false;
            }

            const QString dstFileName = generateFileNameIfExists(dstPath.absoluteFilePath(srcInfo.fileName()));
            const QDir sourceDir(srcInfo.absoluteFilePath());
            const QDir copyDir(dstFileName);
            QDirIterator it(sourceDir.absolutePath(), QDir::Files | QDir::Hidden | QDir::System,
                QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString meta = it.next();
                if (!isAssetMetaFile(meta)) continue;

                const QString copiedMeta = copyDir.absoluteFilePath(sourceDir.relativeFilePath(meta));
                const QString link = m_assetMetaOperations.sourcePath ? m_assetMetaOperations.sourcePath(meta) : QString();
                if (!link.isEmpty()) {
                    const QString source = resolveSourcePath(meta, link);
                    const QString copiedSource = copyDir.absoluteFilePath(sourceDir.relativeFilePath(source));
                    if (!pathInside(sourceDir.absolutePath(), source) || !QFileInfo{source}.isFile()
                        || QFileInfo{resolveSourcePath(copiedMeta, link)} != QFileInfo{QDir::cleanPath(copiedSource)}) {
                        NED_WARNING("Unable to copy {}: source link in {} would not point to a copied file",
                            srcPath.toUtf8().constData(), meta.toUtf8().constData());
                        return false;
                    }
                }
                newMetaFiles << copiedMeta;
            }
            return transaction.copyDirectory(srcPath, dstFileName);
        }

        const QString sourcePath = assetSourcePath(srcPath);
        if (sourcePath.isEmpty()) {
            const QString dstFileName = generateFileNameIfExists(dstPath.absoluteFilePath(srcInfo.fileName()));
            if (!transaction.copyFile(srcPath, dstFileName)) return false;

            if (isAssetMetaFile(srcPath)) {
                newMetaFiles << dstFileName;
            }
            return true;
        }

        // The copy is named after its source, as importer looks for a meta file by the name of the source.
        QString dstSourceName = QFileInfo{sourcePath}.fileName();
        while (QFile::exists(dstPath.absoluteFilePath(dstSourceName))
            || QFile::exists(dstPath.absoluteFilePath(dstSourceName + assetMetaFileExtension))) {
            dstSourceName = generateFileName(dstSourceName);
        }

        const QString dstMetaFile = dstPath.absoluteFilePath(dstSourceName + assetMetaFileExtension);
        if (!transaction.copyFile(sourcePath, dstPath.absoluteFilePath(dstSourceName))
            || !transaction.copyFile(srcPath, dstMetaFile)) {
            return false;
        }

        if (m_assetMetaOperations.setSource && !m_assetMetaOperations.setSource(dstMetaFile, dstSourceName)) {
            NED_ERROR("Failed to set source {} of {}", dstSourceName.toUtf8().constData(), dstMetaFile.toUtf8().constData());
            return false;
        }

        newMetaFiles << dstMetaFile;
        return true;
    };

    for (const QString& srcPath : srcPaths) {
        if (!copyPath(srcPath)) {
            transaction.rollback();
            return false;
        }
    }

    if (m_assetMetaOperations.regenerateUids) {
        for (const QString& metaFile : newMetaFiles) {
            if (!m_assetMetaOperations.regenerateUids(metaFile)) {
                NED_ERROR("Failed to generate new uids of {}", metaFile.toUtf8().constData());
                transaction.rollback();
                return false;
            }
        }
    }

    return true;
}

QString NauFileOperations::generateFileNameIfExists(const QString& absFilePath)
{
    auto result = absFilePath;

    const QFileInfo info{result};
    const NauDir dir = info.absoluteDir();

    QString newFileName = info.fileName();

    while (QFile::exists(result)) {
        newFileName = generateFileName(newFileName);
        result = dir.absoluteFilePath(newFileName);
    }

    return result;
}

QString NauFileOperations::cutOperationMimeType()
{
#ifndef Q_OS_WIN
#warning Cut operation (i.e. drop effect) from/to OS File Browser is implemented for Win.
#endif // !Q_OS_WIN

    return QStringLiteral("Preferred DropEffect");
}

QByteArray NauFileOperations::copyDropEffectData()
{
    return QByteArray::fromRawData("\x05\x00\x00\x00", 4);
}

QByteArray NauFileOperations::cutDropEffectData()
{
    return QByteArray::fromRawData("\x02\x00\x00\x00", 4);
}

QMimeData* NauFileOperations::prepareCopyCut(const QModelIndexList& indexes)
{
    if (indexes.isEmpty()) return nullptr;

    QList<QUrl> urls;

    for (const auto& index : indexes) {
        const QString path = index.data(NauProjectBrowserFileSystemModel::FilePathRole).toString();
        urls.append(QUrl::fromLocalFile(path));

        NED_TRACE("Prepare \"{}\" copy/cut through clipboard", path.toUtf8().constData());
    }

    auto mimeData = new QMimeData;
    mimeData->setUrls(urls);

    return mimeData;
}

bool NauFileOperations::copyPathRecursively(const QString& src, const QString& dst, bool overwrite)
{
    const NauDir srcDir(src);
    if (!srcDir.exists()) return false;

    if (!NauDir().mkpath(dst)) return false;
    const NauDir dstDir = dst;

    for (const QString& dirEntry : srcDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!copyPathRecursively(srcDir.absoluteFilePath(dirEntry), dstDir.absoluteFilePath(dirEntry), overwrite)) return false;
    }

    for (const QString& fileEntry : srcDir.entryList(QDir::Files)) {
        const QString dstAbsFileName = dstDir.absoluteFilePath(fileEntry);

        if (overwrite && NauFile::exists(dstAbsFileName)) {
            NauFile::remove(dstAbsFileName);
        }

        if (!QFile::copy(srcDir.absoluteFilePath(fileEntry), dstAbsFileName)) { 
            return false;
        }
    }

    return true;
}

QString NauFileOperations::generateFileName(const QString& fileName)
{
    const QFileInfo info {fileName} ;
    static const auto dotSeparator = QStringLiteral(".");

    QString extension = info.completeSuffix().isEmpty() ? QString() : dotSeparator + info.completeSuffix();
    if (fileName.endsWith(dotSeparator)) {
        extension = dotSeparator;
    }

    const NauDir dir = info.absoluteDir();
    QString baseFileName = info.baseName();

    static const QRegularExpression rx{"^(.*?)\\((\\d*?)\\)$"};
    int counter = 1;

    const auto match = rx.match(baseFileName);

    // if a name has format 'abcd(number)', we increment number, that is contained in it.
    // 1st matched group is a base file name, 2nd is a counter.
    // e.g.: 'test(5)' -> {1:'test', 2:5}
    if (match.hasMatch() && match.hasCaptured(1) && match.hasCaptured(2)) {
        baseFileName = match.captured(1);
        counter = match.captured(2).toInt() + 1;
    }

    static const auto templateStr = QStringLiteral("%1(%2)%3");
    return templateStr.arg(baseFileName).arg(counter).arg(extension);
}

bool NauFileOperations::movePaths(const QStringList& srcPaths, const QString& dstDir)
{
    const NauDir dstPath = dstDir;
    QStringList destinations;
    for (const QString& srcPath : srcPaths) {
        const QFileInfo source{srcPath};
        const QString destination = dstPath.absoluteFilePath(source.fileName());
        if (source == QFileInfo{destination}) continue;
#ifdef Q_OS_WIN
        constexpr auto sensitivity = Qt::CaseInsensitive;
#else
        constexpr auto sensitivity = Qt::CaseSensitive;
#endif
        if (!source.exists() || QFileInfo::exists(destination)
            || destinations.contains(destination, sensitivity)
            || (source.isDir() && dstPath.absolutePath().startsWith(
                source.absoluteFilePath() + QLatin1Char('/'), sensitivity))) {
            NED_WARNING("Move declined: invalid or conflicting destination {}", destination.toUtf8().constData());
            return false;
        }
        destinations << destination;
    }
    if (!checkSourceDependencies(srcPaths, dstPath.absolutePath())) return false;
    NauFileTransaction transaction;

    for (const QString& srcPath : srcPaths) {
        const QFileInfo srcInfo{srcPath};
        const QString dstFileName = dstPath.absoluteFilePath(srcInfo.fileName());

        // Item is already there.
        if (srcInfo == QFileInfo{dstFileName}) continue;

        bool result = false;
        if (!srcInfo.isDir()) {
            result = transaction.moveFile(srcPath, dstFileName);
        } else if (dstPath.absolutePath().startsWith(srcInfo.absoluteFilePath() + QLatin1Char('/'))) {
            NED_WARNING("Unable to move {} to its own subdirectory {}", srcPath.toUtf8().constData(),
                dstPath.absolutePath().toUtf8().constData());
        } else {
            result = transaction.moveDirectory(srcPath, dstFileName);
        }

        if (!result) {
            transaction.rollback();
            return false;
        }

        NED_TRACE("Successfully moved {} to {}", srcPath.toUtf8().constData(), dstFileName.toUtf8().constData());
    }

    return true;
}

bool NauFileOperations::moveToTrash(const QStringList& paths)
{
    NauFileTransaction transaction;

    for (const QString& path : paths) {
        if (!transaction.moveToTrash(path)) {
            transaction.rollback();
            return false;
        }
    }

    return true;
}

bool NauFileOperations::moveAssetsToTrash(const QStringList& paths)
{
    if (!checkSourceDependencies(paths)) return false;
    QStringList sources;
    for (const QString& path : paths) {
        const QString source = assetSourcePath(path);
        if (!source.isEmpty() && QFileInfo{source}.isFile()
            && assetsSharingSource(path, paths).isEmpty() && !sources.contains(source)) {
            sources << source;
        }
    }

    // Remove all sources before their meta files, so the importer cannot recreate the meta files.
    QStringList pathsToTrash = sources + paths;
    pathsToTrash.removeDuplicates();
    return moveToTrash(pathsToTrash);
}

QString NauFileOperations::assetSourcePath(const QString& path)
{
    if (!isAssetMetaFile(path) || !m_assetMetaOperations.sourcePath) return QString();

    const QString source = m_assetMetaOperations.sourcePath(path);
    return source.isEmpty() ? QString() : resolveSourcePath(path, source);
}

bool NauFileOperations::isAssetMetaFile(const QString& path)
{
    return path.endsWith(QStringLiteral(".nausd"), Qt::CaseInsensitive);
}

QStringList NauFileOperations::assetsSharingSource(const QString& path, const QStringList& ignored)
{
    const QString sourcePath = assetSourcePath(path);
    if (sourcePath.isEmpty()) return {};

    const auto isSameFile = [](const QString& first, const QString& second) {
        return QFileInfo{first} == QFileInfo{second};
    };

    QStringList result;

    const QString root = m_assetMetaOperations.assetRoot.isEmpty()
        ? QFileInfo{sourcePath}.absolutePath() : m_assetMetaOperations.assetRoot;
    QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString metaFilePath = it.next();
        if (!isAssetMetaFile(metaFilePath)) continue;

        const bool skipped = isSameFile(metaFilePath, path) || std::any_of(ignored.begin(), ignored.end(),
            [&](const QString& ignoredPath) {
                return isSameFile(metaFilePath, ignoredPath)
                    || (QFileInfo{ignoredPath}.isDir() && pathInside(ignoredPath, metaFilePath));
            });

        if (!skipped && isSameFile(assetSourcePath(metaFilePath), sourcePath)) {
            result << metaFilePath;
        }
    }

    return result;
}

bool NauFileOperations::checkSourceDependencies(const QStringList& paths, const QString& dstDir)
{
    if (!m_assetMetaOperations.sourcePath) return true;
    const bool moving = !dstDir.isEmpty();
    const auto selectedItem = [&](const QString& path) -> QString {
        for (const QString& item : paths) {
            if (QFileInfo{item} == QFileInfo{path} || (QFileInfo{item}.isDir() && pathInside(item, path))) {
                return item;
            }
        }
        return {};
    };
    const auto destination = [&](const QString& item, const QString& path) {
        const QFileInfo info{item};
        const QString root = QDir{dstDir}.absoluteFilePath(info.fileName());
        return QFileInfo{path} == info ? root
            : QDir{root}.absoluteFilePath(QDir{info.absoluteFilePath()}.relativeFilePath(path));
    };
    QStringList roots{m_assetMetaOperations.assetRoot};
    if (roots.front().isEmpty()) {
        roots.clear();
        for (const QString& path : paths) roots << QFileInfo{path}.absolutePath();
        roots.removeDuplicates();
    }
    for (const QString& root : roots) {
        QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString meta = it.next();
            if (!isAssetMetaFile(meta)) continue;
            const QString authoredSource = m_assetMetaOperations.sourcePath(meta);
            if (authoredSource.isEmpty()) continue;
            const QString source = resolveSourcePath(meta, authoredSource);
            const QString metaItem = selectedItem(meta);
            const QString sourceItem = selectedItem(source);
            const bool crossesSelection = (metaItem.isEmpty() && !sourceItem.isEmpty())
                || (moving && !metaItem.isEmpty() && sourceItem.isEmpty());
            const bool breaksLink = moving && !metaItem.isEmpty() && !sourceItem.isEmpty()
                && QFileInfo{resolveSourcePath(destination(metaItem, meta), authoredSource)}
                    != QFileInfo{QDir::cleanPath(destination(sourceItem, source))};
            if (crossesSelection || breaksLink) {
                NED_WARNING("Operation declined: would break the source link in {}",
                    meta.toUtf8().constData());
                return false;
            }
        }
    }
    return true;
}
