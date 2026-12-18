// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/assets/nau_usd_asset_processor.hpp"
#include "nau/usd_meta_tools/usd_meta_generator.h"
#include "nau/usd_meta_tools/usd_meta_manager.h"
#include "usd_proxy/usd_prim_proxy.h"

#include "nau_log.hpp"
#include "nau_assert.hpp"

#include "pxr/usd/sdf/listEditorProxy.h"
#include "nau/assets/nau_file_types.hpp"
#include "nau/asset_tools/asset_api.h"
#include "nau/shared/file_system.h"

#include <QApplication>
#include "nau/usd_meta_tools/usd_meta_info.h"

#include <algorithm>
#include <format>
#include <utility>

#include <pxr/usd/ar/defineResolver.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/tf/stringUtils.h>

#include "nau/service/service_provider.h"
#include "nau/assets/asset_db.h"

// ** NauUsdTypesResolver

class NauUsdTypesResolver : public NauProjectBrowserItemTypeResolverInterface
{
public:
    ItemTypeDescription resolve(const QString& assetFilePath, const std::optional<std::string> primPath = std::nullopt) const override
    {
        static const std::unordered_map<std::string, ItemTypeDescription> typesMap = {
            { "mesh", { NauEditorFileType::Model, QStringLiteral("Mesh Asset"), QStringLiteral("Mesh asset file")} },
            { "sound", { NauEditorFileType::RawAudio, QStringLiteral("Sound"), QStringLiteral("Sound asset file")} },
            { "audio-container", { NauEditorFileType::AudioContainer, QStringLiteral("Audio Container Asset"), QStringLiteral("Audio Container file")} },
            { "ui", { NauEditorFileType::UI, QStringLiteral("UI"), QStringLiteral("In game ui asset file")} },
            { "vfx", { NauEditorFileType::VFX, QStringLiteral("VFX Asset"), QStringLiteral("VFX file")} },
            { "font", { NauEditorFileType::Font, QStringLiteral("Font Asset"), QStringLiteral("Font file")} },
            { "material", { NauEditorFileType::Material, QStringLiteral("Material Asset"), QStringLiteral("Material file")} },
            { "shader", { NauEditorFileType::Shader, QStringLiteral("Shader Asset"), QStringLiteral("Shader file")} },
            { "texture", { NauEditorFileType::Texture, QStringLiteral("Texture Asset"), QStringLiteral("Texture file")} },
            { "physics-material", { NauEditorFileType::PhysicsMaterial, QStringLiteral("Physics Material"), QStringLiteral("Physics file")} },
            { "scene", { NauEditorFileType::Scene, QStringLiteral("Scene"), QStringLiteral("Scene file")} },
            { "animation", { NauEditorFileType::Animation, QStringLiteral("Animation Asset"), QStringLiteral("Animation file")} },
            { "input", { NauEditorFileType::Action, QStringLiteral("Input Asset"), QStringLiteral("Input file")} },
        };

        if(!assetFilePath.endsWith(".nausd")) 
        {
            return ItemTypeDescription { NauEditorFileType::Unrecognized, {}, {}};
        }

        nau::UsdMetaInfoArray metaInfoArray = nau::UsdMetaManager::instance().getInfo(assetFilePath.toUtf8().constData());

        if (metaInfoArray.empty()) {
            return ItemTypeDescription { NauEditorFileType::Unrecognized, {}, {}};
        }

        // TODO: Refactor source getting. Get it from UsdMetaInfo
        auto stage = pxr::UsdStage::Open(assetFilePath.toStdString(), pxr::UsdStage::LoadNone);

        if (!stage) {
            return ItemTypeDescription { NauEditorFileType::Unrecognized, {}, {}};
        }

        std::string typeName;
        // TODO Parse tree correctly
        for (const auto& metaInfo : metaInfoArray) {
            findUnderlyingTypeName(metaInfo, typeName);
        }

        auto element = typesMap.find(typeName);
        if (element == typesMap.end()) {
            return ItemTypeDescription { NauEditorFileType::Unrecognized, {}, {}};
        }

        return element->second;
    }

    void findUnderlyingTypeName(const nau::UsdMetaInfo& root, std::string& typeName) const
    {
        /*
        * When we parse metaInfo we have 2 options:
        * - 1 size array that contains undefined (usda)
        * - 2 size array that contains type information. (nausd).
        * We need to find a child that has no children and 
        * the type is different from group and undefined. 
        * This child will store the name of the type. 
        * For optimisation, we can exit after 
        * the first type name found.
        */

        // TODO Parse tree correctly
        if (root.type != "group" && root.type != "undefined") {
            typeName = root.type;
        }

        if (root.type != "group" && root.type != "undefined" && root.children.empty()) {
            typeName = root.type;
        }

        for (const auto& child : root.children) {
            findUnderlyingTypeName(child, typeName);
        }
    }
};


// ** NauUsdAssetProcessor

namespace
{
    // Updates the file modification time so that the import job recompiles the asset instead of
    // treating it as up to date.
    bool touchFile(const std::filesystem::path& path)
    {
        std::error_code ec;
        std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ec);
        if (ec)
        {
            NED_ERROR("Failed to update the modification time of {}: {}", nau::pathToUtf8(path), ec.message());
            return false;
        }

        return true;
    }

    // Returns the path the import job compares the modification time recorded in the asset database
    // against to decide whether the asset needs recompilation. Material assets are self-contained,
    // so their source file is the meta file itself; all the other assets reference their source
    // file from the meta file.
    std::string dirtyCheckSourcePath(const std::filesystem::path& assetPath, nau::IAssetDB& assetDb, const nau::Uid& uid)
    {
        const std::string assetPathUtf8 = nau::pathToUtf8(assetPath);
        nau::UsdMetaInfoArray assetInfo = nau::UsdMetaManager::instance().getInfo(assetPathUtf8);
        if (!assetInfo.empty() && assetInfo[0].type == "material")
        {
            return assetPathUtf8;
        }

        const std::string nausdRelativePath = nau::pathToUtf8(nau::FileSystemExtensions::getRelativeAssetPath(assetPath, false));
        eastl::string sourceRelativePath = assetDb.getSourcePathFromNausdPath(nausdRelativePath.c_str());

        std::string sourceAbsolutePath;
        if (!sourceRelativePath.empty())
        {
            sourceAbsolutePath = nau::FileSystemExtensions::resolveToNativePathContentFolder(sourceRelativePath.c_str());
        }

        std::error_code ec;
        const std::filesystem::path nativeSourcePath = std::filesystem::u8path(sourceAbsolutePath);
        if (sourceAbsolutePath.empty() || !std::filesystem::exists(nativeSourcePath, ec) || std::filesystem::is_directory(nativeSourcePath, ec))
        {
            // The meta file was renamed, so look the source file up by the uid instead.
            // AssetDB lookups return an empty string for an unknown key, never throw.
            sourceRelativePath = assetDb.getSourcePathFromUid(uid);
            if (!sourceRelativePath.empty())
            {
                sourceAbsolutePath = nau::FileSystemExtensions::resolveToNativePathContentFolder(sourceRelativePath.c_str());
            }
        }

        return sourceAbsolutePath;
    }

    std::string replaceSourceFileName(const std::string& authoredPath, const std::string& oldFileName, const std::string& newFileName)
    {
        const size_t separator = authoredPath.find_last_of("/\\");
        const size_t fileNameStart = separator == std::string::npos ? 0 : separator + 1;
        if (authoredPath.compare(fileNameStart, std::string::npos, oldFileName) != 0)
        {
            return {};
        }

        return authoredPath.substr(0, fileNameStart) + newFileName;
    }

    // Rewrites all references to a source file (asset path attributes and payloads) inside a meta stage.
    template<typename ReplacePath>
    bool rewriteSourceReferences(const pxr::UsdStageRefPtr& stage, ReplacePath replacePath)
    {
        bool changed = false;
        for (const pxr::UsdPrim& prim : stage->TraverseAll())
        {
            for (const pxr::UsdAttribute& attr : prim.GetAttributes())
            {
                if (attr.GetTypeName() != pxr::SdfValueTypeNames->Asset)
                {
                    continue;
                }

                pxr::SdfAssetPath assetPath;
                if (!attr.Get(&assetPath))
                {
                    continue;
                }

                const std::string newPath = replacePath(assetPath.GetAssetPath());
                if (!newPath.empty())
                {
                    if (!attr.Set(pxr::SdfAssetPath(newPath)))
                    {
                        return false;
                    }
                    changed = true;
                }
            }

            pxr::SdfPrimSpecHandle primSpec = stage->GetRootLayer()->GetPrimAtPath(prim.GetPath());
            if (!primSpec)
            {
                continue;
            }

            const pxr::SdfPayloadVector payloadList = primSpec->GetPayloadList().GetAppliedItems();
            for (const pxr::SdfPayload& payload : payloadList)
            {
                const std::string newPath = replacePath(payload.GetAssetPath());
                if (!newPath.empty())
                {
                    primSpec->GetPayloadList().ReplaceItemEdits(payload,
                        pxr::SdfPayload(newPath, payload.GetPrimPath(), payload.GetLayerOffset()));
                    changed = true;
                }
            }
        }

        return changed;
    }

    bool rewriteSourceReferences(const pxr::UsdStageRefPtr& stage, const std::string& oldFileName, const std::string& newFileName)
    {
        return rewriteSourceReferences(stage, [&](const std::string& authoredPath) {
            return replaceSourceFileName(authoredPath, oldFileName, newFileName);
        });
    }

    bool renameAssetPrim(const pxr::UsdStageRefPtr& stage, const pxr::UsdPrim& prim, const std::string& newPrimName)
    {
        pxr::SdfPrimSpecHandle primSpec = stage->GetRootLayer()->GetPrimAtPath(prim.GetPath());
        if (!primSpec || !primSpec->SetName(newPrimName))
        {
            NED_WARNING("Failed to rename the asset prim {} to {}", prim.GetPath().GetString(), newPrimName);
            return false;
        }

        return true;
    }

    // New material prims are named after the material file. The same convention is used here so that
    // material references keep displaying the actual material name.
    std::string materialPrimName(const std::filesystem::path& assetPath, const std::string& uidSuffix = std::string())
    {
        std::string stem = nau::pathToUtf8(assetPath.stem());
        std::replace(stem.begin(), stem.end(), '(', '_');
        std::erase(stem, ')');

        // A copied folder keeps the same file names, so a copied material gets a uid suffix in addition
        // to the file stem to keep its prim name unique.
        const std::string name = uidSuffix.empty() ? std::format("material_{}", stem) : std::format("material_{}_{}", stem, uidSuffix);
        return pxr::TfMakeValidIdentifier(name);
    }
}  // namespace

void NauUsdAssetProcessor::setAssetFileUid(const std::filesystem::path& assetSource)
{
    auto stage = pxr::UsdStage::Open(nau::pathToUtf8(assetSource));
    if (!stage) {
        return;
    }

    for (const pxr::UsdPrim& prim : stage->Traverse())
    {
        UsdProxy::UsdProxyPrim proxyPrim(prim);
        auto proxyProp = proxyPrim.getProperty(pxr::TfToken("uid"));
        if (proxyProp) {
            auto uid = nau::Uid::generate();
            proxyProp->setValue(pxr::VtValue(nau::toString(uid)));
        }
    }

    stage->Save();
}

bool NauUsdAssetProcessor::ensureUniqueUid(const std::filesystem::path& assetPath)
{
    const std::string assetPathUtf8 = nau::pathToUtf8(assetPath);
    try
    {
        auto stage = pxr::UsdStage::Open(assetPathUtf8, pxr::UsdStage::LoadNone);
        if (!stage)
        {
            NED_ERROR("Failed to open the asset meta file {}", assetPathUtf8);
            return false;
        }

        nau::IAssetDB& assetDb = nau::getServiceProvider().get<nau::IAssetDB>();
        const bool isMaterial = createTypeResolver()->resolve(QString::fromUtf8(assetPathUtf8.c_str())).type == NauEditorFileType::Material;

        std::vector<std::pair<nau::Uid, pxr::UsdPrim>> movedUidPrims;
        std::vector<pxr::UsdPrim> copiedUidPrims;

        // Inspect locally authored UID attributes even on unloaded payload prims.
        for (const pxr::UsdPrim& prim : stage->TraverseAll())
        {
            const pxr::UsdAttribute uidAttr = prim.GetAttribute(pxr::TfToken("uid"));
            if (!uidAttr || !stage->GetRootLayer()->GetAttributeAtPath(uidAttr.GetPath()))
            {
                continue;
            }

            std::string currentUid;
            if (!uidAttr.Get(&currentUid))
            {
                continue;
            }

            const auto parsedUid = nau::Uid::parseString(currentUid);
            if (!parsedUid)
            {
                continue;
            }

            // The uid belongs to the asset this file was copied from only if that asset's file still exists.
            // An unknown uid means a brand new asset, a missing original file means the asset was renamed or moved:
            // in both cases the uid must be kept, otherwise references to the asset are lost.
            // Note: getNausdPathFromUid returns an empty string for an unknown uid (logging a warning),
            // it never throws, so an empty result is handled by the checks below.
            const eastl::string registeredNausdPath = assetDb.getNausdPathFromUid(*parsedUid);
            if (registeredNausdPath.empty())
            {
                continue;
            }

            const std::filesystem::path registeredAssetPath = std::filesystem::u8path(nau::FileSystemExtensions::resolveToNativePathContentFolder(registeredNausdPath.c_str()));

            std::error_code ec;
            const bool registeredFileExists = std::filesystem::exists(registeredAssetPath, ec);
            if (ec)
            {
                NED_ERROR("Failed to check the asset file registered for the uid {}: {}", currentUid, ec.message());
                return false;
            }

            if (!registeredFileExists)
            {
                // The asset was renamed or moved: the uid is kept, but the asset must be reimported to update
                // the path stored in the asset database.
                movedUidPrims.emplace_back(*parsedUid, prim);
                continue;
            }

            const bool isSameFile = std::filesystem::equivalent(registeredAssetPath, assetPath, ec);
            if (ec)
            {
                NED_ERROR("Failed to compare the asset file {} with the file registered for the uid {}: {}", assetPathUtf8, currentUid, ec.message());
                return false;
            }

            if (!isSameFile)
            {
                // The file is a copy of a registered asset: its uid must be replaced to keep asset references intact.
                copiedUidPrims.push_back(prim);
            }
        }

        if (!movedUidPrims.empty())
        {
            // Renaming keeps the file modification time, so the import job would treat the asset as up to date
            // and keep the old path in the asset database. Touch the files the import job checks to make the
            // asset reimport under its new path.
            if (!touchFile(assetPath))
            {
                return false;
            }

            for (const auto& movedAsset : movedUidPrims)
            {
                const std::string sourcePath = dirtyCheckSourcePath(assetPath, assetDb, movedAsset.first);
                if (sourcePath != assetPathUtf8)
                {
                    if (sourcePath.empty())
                    {
                        NED_WARNING("Source file of the renamed asset {} was not found, the asset database will keep the old source path", assetPathUtf8);
                    }
                    else
                    {
                        std::error_code ec;
                        const std::filesystem::path nativeSourcePath = std::filesystem::u8path(sourcePath);
                        if (!std::filesystem::exists(nativeSourcePath, ec) || ec)
                        {
                            NED_WARNING("Source file {} of the renamed asset {} was not found, the asset database will keep the old source path", sourcePath, assetPathUtf8);
                        }
                        else if (!touchFile(nativeSourcePath))
                        {
                            return false;
                        }
                    }
                }
            }
        }

        // A renamed or moved material keeps its uid, but its prim is renamed after the new file,
        // so material references in mesh settings keep displaying the actual material name.
        if (!movedUidPrims.empty() && isMaterial)
        {
            for (auto movedAsset = movedUidPrims.rbegin(); movedAsset != movedUidPrims.rend(); ++movedAsset)
            {
                const auto& [uid, prim] = *movedAsset;
                const std::string uidSuffix = movedUidPrims.size() > 1 ? std::string(nau::toString(uid).c_str()).substr(0, 8) : std::string();
                if (!renameAssetPrim(stage, prim, materialPrimName(assetPath, uidSuffix)))
                {
                    return false;
                }
            }
        }

        for (const pxr::UsdPrim& prim : copiedUidPrims)
        {
            const pxr::UsdAttribute uidAttr = prim.GetAttribute(pxr::TfToken("uid"));

            const std::string newUid = nau::toString(nau::Uid::generate());
            if (!uidAttr.Set(newUid))
            {
                NED_ERROR("Failed to replace a duplicate uid in {}", assetPathUtf8);
                return false;
            }

            NED_INFO("Replaced duplicate uid in {} with {}", assetPathUtf8, newUid);

            // The renderer batches material instances by prim name, so a copy with the original prim name
            // would be drawn with the original material.
            if (isMaterial)
            {
                if (!renameAssetPrim(stage, prim, materialPrimName(assetPath, newUid.substr(0, 8))))
                {
                    NED_ERROR("Failed to rename the prim of the copied material in {}", assetPathUtf8);
                    return false;
                }
            }
        }

        if (!copiedUidPrims.empty() || (!movedUidPrims.empty() && isMaterial))
        {
            if (!stage->GetRootLayer()->Save())
            {
                NED_ERROR("Failed to save the asset meta file {}", assetPathUtf8);
                return false;
            }
        }

        return true;
    }
    catch (const std::exception& e)
    {
        NED_ERROR("Exception occurred while ensuring a unique uid for {}: {}", assetPathUtf8, e.what());
        return false;
    }
    catch (...)
    {
        NED_ERROR("Unknown exception occurred while ensuring a unique uid for {}", assetPathUtf8);
        return false;
    }
}

bool NauUsdAssetProcessor::renamePairedAsset(const std::filesystem::path& oldAssetMetaPath, const std::filesystem::path& newAssetMetaPath)
{
    // The paired source file name is the meta file name without the meta extension.
    const std::filesystem::path oldSourcePath = std::filesystem::path(oldAssetMetaPath).replace_extension();
    const std::filesystem::path newSourcePath = std::filesystem::path(newAssetMetaPath).replace_extension();
    const std::string oldFileName = oldSourcePath.filename().string();
    const std::string newFileName = newSourcePath.filename().string();

    std::error_code ec;
    std::filesystem::rename(oldSourcePath, newSourcePath, ec);
    if (ec)
    {
        NED_ERROR("Failed to rename the asset source file {} to {}: {}", oldSourcePath.string(), newSourcePath.string(), ec.message());
        return false;
    }

    auto stage = pxr::UsdStage::Open(oldAssetMetaPath.string(), pxr::UsdStage::LoadNone);
    if (!stage || !rewriteSourceReferences(stage, oldFileName, newFileName) || !stage->GetRootLayer()->Save())
    {
        NED_ERROR("Failed to rebind the asset meta file {} to the source {}", oldAssetMetaPath.string(), newFileName);
        std::filesystem::rename(newSourcePath, oldSourcePath, ec);
        return false;
    }

    std::filesystem::rename(oldAssetMetaPath, newAssetMetaPath, ec);
    if (ec)
    {
        NED_ERROR("Failed to rename the asset meta file {} to {}: {}", oldAssetMetaPath.string(), newAssetMetaPath.string(), ec.message());

        // Roll the source file and the meta content back.
        auto rollback = pxr::UsdStage::Open(oldAssetMetaPath.string(), pxr::UsdStage::LoadNone);
        if (rollback)
        {
            rewriteSourceReferences(rollback, newFileName, oldFileName);
            rollback->GetRootLayer()->Save();
        }
        std::filesystem::rename(newSourcePath, oldSourcePath, ec);
        return false;
    }

    // std::filesystem::rename preserves the source file modification time, so the import pipeline
    // would treat the renamed asset as unchanged and skip updating its database record, leaving
    // the stale source path in the asset database. Bump the time stamp so the watcher-driven
    // reimport compiles the asset and updates the record by the preserved uid.
    std::filesystem::last_write_time(newSourcePath, std::filesystem::file_time_type::clock::now(), ec);

    return true;
}

bool NauUsdAssetProcessor::duplicatePairedAsset(const std::filesystem::path& assetMetaPath, const std::filesystem::path& newAssetMetaPath, const std::filesystem::path& newSourcePath)
{
    const std::string authoredSource = assetSourceFile(assetMetaPath.string());
    if (authoredSource.empty())
    {
        return false;
    }

    const auto sourceDir = assetMetaPath.parent_path();
    const auto sourcePath = (sourceDir / authoredSource).lexically_normal();
    const std::string newFileName = newSourcePath.filename().string();

    std::error_code ec;
    if (!std::filesystem::copy_file(sourcePath, newSourcePath, std::filesystem::copy_options::none, ec) || ec)
    {
        NED_ERROR("Failed to copy the asset source file {} to {}: {}", sourcePath.string(), newSourcePath.string(), ec.message());
        return false;
    }

    // Export the meta with the source references rebound to the new source file, so the copy is an
    // independent asset. The copy keeps the original uid: ensureUniqueUid replaces it on import.
    const auto copyLayer = pxr::SdfLayer::OpenAsAnonymous(assetMetaPath.string());
    const auto stage = copyLayer ? pxr::UsdStage::Open(copyLayer, pxr::UsdStage::LoadNone) : pxr::UsdStageRefPtr{};
    const auto replaceCopiedSource = [&](const std::string& authoredPath) -> std::string {
        if (authoredPath.empty())
        {
            return {};
        }

        std::error_code compareError;
        const auto referencedPath = (sourceDir / authoredPath).lexically_normal();
        return std::filesystem::equivalent(referencedPath, sourcePath, compareError) ? newFileName : std::string{};
    };
    if (!stage || !rewriteSourceReferences(stage, replaceCopiedSource) ||
        !stage->GetRootLayer()->Export(newAssetMetaPath.string()))
    {
        NED_ERROR("Failed to create the asset meta copy {}", newAssetMetaPath.string());
        std::filesystem::remove(newSourcePath, ec);
        std::filesystem::remove(newAssetMetaPath, ec);
        return false;
    }

    return true;
}

int NauUsdAssetProcessor::importAsset(const std::filesystem::path& project, const std::filesystem::path& assetSource)
{
    auto args = std::make_unique<nau::ImportAssetsArguments>();

    args->projectPath = nau::pathToUtf8(project);
    if (!assetSource.empty()) {
        args->assetPath = nau::pathToUtf8(assetSource);
    }

    // TODO: remove this code when compiler sequence will be in right order.
    int result = 1;
    for (int i = 0; i < 4 && result != 0; ++i)
    {
        result = nau::importAssets(args.get());
        nau::getServiceProvider().get<nau::IAssetDB>().reloadAssetDB("assets_database/database.db");
    }

    return result;
}

std::string NauUsdAssetProcessor::sourcePathFromAssetFile(const std::string& assetPath)
{
    // TODO: Refactor source getting. Get it from UsdMetaInfo
    auto stage = pxr::UsdStage::Open(assetPath);
    if (!stage) {
        return std::string();
    }

    auto rootPrim = stage->GetPrimAtPath(pxr::SdfPath("/Root"));
    if (!rootPrim) {
        return std::string();
    }

    auto proxyPrim = UsdProxy::UsdProxyPrim(rootPrim);

    auto pathProperty = proxyPrim.getProperty(pxr::TfToken("path"));

    if (pathProperty) {
        pxr::VtValue val;
        pathProperty->getValue(&val);

        if (val.IsHolding<pxr::SdfAssetPath>()) {
            return val.Get<pxr::SdfAssetPath>().GetResolvedPath();
        }
    }

    auto uidProperty = proxyPrim.getProperty(pxr::TfToken("uid"));
    if (uidProperty)
    {
        pxr::VtValue val;
        uidProperty->getValue(&val);

        if (val.IsHolding<std::string>())
        {
            std::string stringUID = val.Get<std::string>();
            auto uid = nau::Uid::parseString(stringUID);
            auto& assetDb = nau::getServiceProvider().get<nau::IAssetDB>();
            // Returns struct from DB (using UID)
            const auto& assetMetaInfo = assetDb.findAssetMetaInfoByUid(*uid);
            // Returns the path to the content folder (no more)
            const auto& assetFolderPath = PXR_NS::ArGetResolver().Resolve("uid:" + stringUID);

            return assetFolderPath.GetPathString() + "\\" + std::string(assetMetaInfo.sourcePath.c_str());
        }
    }

    return std::string();
}

std::string NauUsdAssetProcessor::assetSourceFile(const std::string& metaFilePath)
{
    // The path is taken from the meta file itself, not from asset database: database records aren't updated
    // on moving, and a copied meta file has the same uid, so the database would point to the source of the original.
    for (const nau::UsdMetaInfo& meta : nau::UsdMetaManager::instance().getInfo(metaFilePath)) {
        if (meta.assetSourcePath.empty()) {
            continue;
        }

        return meta.assetSourcePath;
    }

    return std::string();
}

std::string_view NauUsdAssetProcessor::assetFileFilter() const
{
    static constexpr std::string_view assetExtensionFilter = "*.nausd";
    return assetExtensionFilter;
}

std::string_view NauUsdAssetProcessor::assetFileExtension() const
{
    static constexpr std::string_view assetExtension = ".nausd";
    return assetExtension;
}

bool NauUsdAssetProcessor::isAssetMetaFile(const std::string& assetFilePath)
{
    // TODO: Check asset file extension (.nausd)
    return isAssetValid(assetFilePath);
}

bool NauUsdAssetProcessor::isAssetValid(const std::string& assetFilePath)
{
    nau::UsdMetaInfoArray metaInfoArray = nau::UsdMetaManager::instance().getInfo(assetFilePath);

    if (metaInfoArray.empty()) {
        return false;
    }

    // Find at least one valid asset
    // An invalid asset could potentially be loaded
    // If we ignore at least one valid asset here, 
    // we cannot add assets to a resource widget of that type 
    // (vfx, mesh, ui e t.c.).
    bool isValid = false;
    for (const nau::UsdMetaInfo& meta : metaInfoArray) {
        if (meta.isValid) {
            isValid = true;
        }
    }
    return isValid;
}

std::vector<std::string> NauUsdAssetProcessor::getAssetPrimsPath(const std::string& assetPath)
{
    std::vector<std::string> subAssetsPath;

    nau::UsdMetaInfoArray metaInfoArray = nau::UsdMetaManager::instance().getInfo(assetPath);

    if (metaInfoArray.empty()) {
        return subAssetsPath;
    }

    std::function<void(nau::UsdMetaInfoArray&)> getAllSubAssetPaths;

    getAllSubAssetPaths = [&subAssetsPath, &getAllSubAssetPaths](nau::UsdMetaInfoArray& metaInfoArray){
        for (nau::UsdMetaInfo& meta : metaInfoArray) {
            if (meta.isValid) {
                subAssetsPath.push_back(meta.metaSourcePath);
                getAllSubAssetPaths(meta.children);
            }
        }
    };

    getAllSubAssetPaths(metaInfoArray);
    return subAssetsPath;
}

std::shared_ptr<NauProjectBrowserItemTypeResolverInterface> NauUsdAssetProcessor::createTypeResolver()
{
    return std::make_shared<NauUsdTypesResolver>();
}
