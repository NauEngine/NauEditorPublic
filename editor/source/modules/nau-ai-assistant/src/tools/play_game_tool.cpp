// play_game_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau/app/nau_editor_interface.hpp"
#include "nau/app/nau_editor_window_interface.hpp"
#include "nau_main_toolbar.hpp"

#include <QMetaObject>


namespace
{
    const char* noArgsSchema = R"json({"type": "object", "properties": {}})json";

    // Play/stop goes through the main toolbar slots, the same code path the
    // Play button uses, so the toolbar visuals and the engine state stay in
    // sync (calling NauPlayCommands directly leaves the UI unaware).
    ToolResult invokeToolbarSlot(NauEditorInterface* mainEditor, const char* slot, const char* doneText)
    {
        ToolResult result;
        if (mainEditor == nullptr) {
            result.isError = true;
            result.content = "Editor window is not available.";
            return result;
        }

        NauMainToolbar* toolbar = mainEditor->mainWindow().toolbar();
        if (toolbar == nullptr) {
            result.isError = true;
            result.content = "Main toolbar is not available.";
            return result;
        }

        const bool invoked = QMetaObject::invokeMethod(toolbar, slot, Qt::DirectConnection);
        if (!invoked) {
            result.isError = true;
            result.content = std::string("Failed to invoke toolbar slot: ") + slot;
            return result;
        }

        result.content = doneText;
        return result;
    }
}  // namespace


namespace Nau::AiTools
{
    void registerPlayGameTool(ToolRegistry& registry, NauEditorInterface* mainEditor)
    {
        ToolDefinition definition;
        definition.name = "play_game";
        definition.description = "Enters play mode (runs the game). Reversible - call stop_game to exit back to the editor.";
        definition.parametersJsonSchema = noArgsSchema;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [mainEditor](const std::string&) {
            ToolResult result = invokeToolbarSlot(mainEditor, "handlePlay", "Play mode started.");
            if (!result.isError) {
                result.summary = "play mode started";
            }
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }

    void registerStopGameTool(ToolRegistry& registry, NauEditorInterface* mainEditor)
    {
        ToolDefinition definition;
        definition.name = "stop_game";
        definition.description = "Exits play mode and returns to the editor.";
        definition.parametersJsonSchema = noArgsSchema;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [mainEditor](const std::string&) {
            ToolResult result = invokeToolbarSlot(mainEditor, "handleStop", "Play mode stopped.");
            if (!result.isError) {
                result.summary = "play mode stopped";
            }
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
