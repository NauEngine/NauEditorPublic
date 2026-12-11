// play_game_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"
#include "nau/playmode/nau_play_commands.hpp"


namespace
{
    const char* noArgsSchema = R"json({"type": "object", "properties": {}})json";
}  // namespace


namespace Nau::AiTools
{
    void registerPlayGameTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "play_game";
        definition.description = "Enters play mode (runs the game). Reversible - call stop_game to exit back to the editor.";
        definition.parametersJsonSchema = noArgsSchema;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string&) {
            ToolResult result;
            NauPlayCommands::startPlay();
            result.summary = "play mode started";
            result.content = "Play mode started.";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }

    void registerStopGameTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "stop_game";
        definition.description = "Exits play mode and returns to the editor.";
        definition.parametersJsonSchema = noArgsSchema;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string&) {
            ToolResult result;
            NauPlayCommands::stopPlay();
            result.summary = "play mode stopped";
            result.content = "Play mode stopped.";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
