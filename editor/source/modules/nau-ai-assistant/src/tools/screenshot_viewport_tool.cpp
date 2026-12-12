// screenshot_viewport_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau/editor-engine/nau_editor_engine_services.hpp"
#include "nau/viewport/nau_viewport_manager.hpp"

#include <QDir>
#include <QPixmap>
#include <QStandardPaths>
#include <QDateTime>

#include <string>


namespace Nau::AiTools
{
    void registerScreenshotViewportTool(ToolRegistry& registry, NauEditorInterface* mainEditor)
    {
        ToolDefinition definition;
        definition.name = "screenshot_viewport";
        definition.description = "Captures the active viewport to a PNG file and returns its path.";
        definition.parametersJsonSchema = R"json({"type": "object", "properties": {}})json";
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string&) {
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

            const QString shotsDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/ai_shots";
            QDir().mkpath(shotsDir);
            const QString filePath = shotsDir + "/shot_" + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss_zzz")) + ".png";

            const QPixmap pixmap = viewport->grab();
            if (!pixmap.save(filePath, "PNG")) {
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
