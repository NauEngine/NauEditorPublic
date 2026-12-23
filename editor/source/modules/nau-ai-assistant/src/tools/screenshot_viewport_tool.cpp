// screenshot_viewport_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau/app/nau_editor_interface.hpp"
#include "nau/editor-engine/nau_editor_engine_services.hpp"
#include "nau/viewport/nau_viewport_manager.hpp"
#include "project/nau_project.hpp"

#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>
#include <QStandardPaths>

#include <string>


namespace Nau::AiTools
{
    void registerScreenshotViewportTool(ToolRegistry& registry, NauEditorInterface* mainEditor)
    {
        ToolDefinition definition;
        definition.name = "screenshot_viewport";
        definition.description = "Captures the active viewport to a PNG file inside the project and returns its path.";
        definition.parametersJsonSchema = R"json({"type": "object", "properties": {}})json";
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [mainEditor](const std::string&) {
            ToolResult result;

            auto viewportManager = Nau::EditorEngine().viewportManager();
            if (viewportManager == nullptr) {
                result.isError = true;
                result.content = "Viewport manager is not available.";
                return result;
            }

            NauViewportWidget* viewport = viewportManager->mainViewport();
            if (viewport == nullptr) {
                result.isError = true;
                result.content = "Viewport is not available.";
                return result;
            }

            // Save inside the project so the agent gets a project-relative path;
            // fall back to the app data dir when no project is open.
            QString shotsDir;
            if (mainEditor != nullptr && mainEditor->currentProject() != nullptr) {
                shotsDir = mainEditor->currentProject()->dir().absolutePath() + "/ai_shots";
            } else {
                shotsDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/ai_shots";
            }
            QDir().mkpath(shotsDir);
            const QString filePath = shotsDir + "/shot_" + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss_zzz")) + ".png";

            // The viewport renders to a native surface, so QWidget::grab() returns
            // black. Capture the presented frame from the screen region instead.
            const QPoint topLeft = viewport->mapToGlobal(QPoint(0, 0));
            const QSize viewportSize = viewport->size();
            const QPixmap pixmap = QGuiApplication::primaryScreen()->grabWindow(
                0, topLeft.x(), topLeft.y(), viewportSize.width(), viewportSize.height());
            if (pixmap.isNull() || !pixmap.save(filePath, "PNG")) {
                result.isError = true;
                result.content = "Failed to save the screenshot.";
                return result;
            }

            result.summary = "screenshot saved";
            result.content = "Viewport screenshot saved to " + filePath.toStdString() + " (" + std::to_string(pixmap.width()) + "x" + std::to_string(pixmap.height()) + ").";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
