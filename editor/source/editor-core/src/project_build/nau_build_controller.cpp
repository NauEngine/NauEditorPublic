// nau_build_controller.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau/project_build/nau_build_controller.hpp"

#include "nau/compiler/nau_source_compiler.hpp"
#include "nau/nau_editor_engine_log.hpp"
#include "nau_log.hpp"
#include "project/nau_project.hpp"

#include <QPointer>
#include <QThread>

#include <utility>
#include <vector>


// ** NauBuildController

NauBuildController::NauBuildController(const NauProject& project, QObject* parent)
    : QObject(parent)
    , m_project(project)
{
}

NauBuildController::~NauBuildController()
{
    cancel();
    if (m_thread != nullptr) {
        m_thread->wait();
        delete m_thread;
    }
}

bool NauBuildController::isBuilding() const
{
    return m_thread != nullptr;
}

void NauBuildController::cancel()
{
    if (m_cancelFlag) {
        m_cancelFlag->store(true);
    }
}

void NauBuildController::startBuild(const QString& configName)
{
    if (m_thread != nullptr) {
        return;
    }

    m_cancelFlag = std::make_shared<std::atomic_bool>(false);

    NauSourceCompiler::NauBuildSettings settings;
    settings.configName = configName;
    settings.preset = QStringLiteral("win_vs2022_x64_dll");
    settings.targetDir = m_project.path().root().absoluteFilePath("publish");
    settings.openAfterBuild = false;

    const QString projectRootDir = m_project.dir().absolutePath();
    const QString buildTool = m_project.buildToolPath();

    struct Result
    {
        bool success = false;
        std::vector<std::string> logs;
    };
    auto result = std::make_shared<Result>();
    auto cancelFlag = m_cancelFlag;

    QPointer<NauBuildController> guard(this);
    auto progressSink = [guard](const NauSourceCompiler::NauBuildProgress& progress) {
        if (!guard) {
            return;
        }
        QMetaObject::invokeMethod(guard.data(), [guard, progress]() {
            if (!guard) {
                return;
            }
            QString message = progress.stage;
            if (!progress.file.isEmpty()) {
                message += QStringLiteral(": ") + progress.file;
            }
            emit guard->eventBuildProgress(message);
        }, Qt::QueuedConnection);
    };

    m_thread = QThread::create([this, result, cancelFlag, progressSink, settings, projectRootDir, buildTool]() {
        NauWinDllCompilerCpp compiler;
        // Use the same flow as the editor's Build button (publish/package). A real
        // compile (compileProjectSource) would try to relink the game module DLL
        // that the editor currently has loaded, failing with LNK1168 and leaving
        // the agent retrying the build in a loop.
        result->success = compiler.buildProject(settings, projectRootDir, buildTool, result->logs,
            [](const QString&) {}, [cancelFlag]() { return cancelFlag->load(); }, progressSink);
    });

    connect(m_thread, &QThread::finished, this, [this, result, cancelFlag]() {
        m_thread->wait();
        delete std::exchange(m_thread, nullptr);
        m_cancelFlag.reset();

        for (const auto& log : result->logs) {
            NauLog::buildLogger().logMessage(NauEngineLogLevel::Info, "BuildProject", __FILE__, __LINE__, log);
        }
        emit eventBuildFinished(result->success);
    }, Qt::QueuedConnection);

    emit eventBuildStarted();
    m_thread->start();
}
