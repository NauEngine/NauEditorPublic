// nau_build_controller.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Non-UI build runner: triggers the project build on a background thread and
// reports progress/completion via Qt signals. Extracted so the AI assistant
// (and other modules) can build without opening the build dialog.

#pragma once

#include "nau/nau_editor_config.hpp"

#include <QObject>
#include <QString>

#include <atomic>
#include <memory>


class NauProject;
class QThread;


// ** NauBuildController

class NAU_EDITOR_API NauBuildController : public QObject
{
    Q_OBJECT

public:
    explicit NauBuildController(const NauProject& project, QObject* parent = nullptr);
    ~NauBuildController() override;

    // Starts an asynchronous build. No-op if a build is already running.
    void startBuild(const QString& configName);

    void cancel();
    bool isBuilding() const;

signals:
    void eventBuildStarted();
    void eventBuildProgress(const QString& message);
    void eventBuildFinished(bool success);

private:
    const NauProject& m_project;
    QThread* m_thread = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
};
