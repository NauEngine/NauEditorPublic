// nau_ai_tools.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Registration helpers for the AI assistant MVP tools.

#pragma once

#include "agent/tool_registry.hpp"

#include <string>


class NauBuildController;
class NauEditorInterface;


// ** Nau::AiTools

namespace Nau::AiTools
{
    void registerReadProjectFileTool(ToolRegistry& registry, const std::string& projectRoot);
    void registerWriteProjectFileTool(ToolRegistry& registry, const std::string& projectRoot);
    void registerListFilesTool(ToolRegistry& registry, const std::string& projectRoot);
    void registerSelectionInfoTool(ToolRegistry& registry);
    void registerSceneQueryTool(ToolRegistry& registry);
    void registerBuildLogTool(ToolRegistry& registry);
    void registerRuntimeLogTool(ToolRegistry& registry);
    void registerPlayGameTool(ToolRegistry& registry, NauEditorInterface* mainEditor);
    void registerStopGameTool(ToolRegistry& registry, NauEditorInterface* mainEditor);
    void registerAskUserTool(ToolRegistry& registry);
    void registerSceneCreateObjectTool(ToolRegistry& registry);
    void registerSceneDeleteObjectTool(ToolRegistry& registry);
    void registerSceneSetPropertyTool(ToolRegistry& registry);
    void registerSceneMoveObjectTool(ToolRegistry& registry);
    void registerCreateComponentTool(ToolRegistry& registry, const std::string& projectRoot);
    void registerReadEngineApiTool(ToolRegistry& registry);
    void registerScreenshotViewportTool(ToolRegistry& registry, NauEditorInterface* mainEditor);
    void registerBuildProjectTool(ToolRegistry& registry, NauBuildController* controller);

    void registerAllTools(ToolRegistry& registry, const std::string& projectRoot, NauEditorInterface* mainEditor);

    // Forces creation of the build-log ring buffer (subscribes to the build
    // logger) as early as possible, so build messages are not lost before the
    // first get_build_log call.
    void initializeBuildLogBuffer();
}  // namespace Nau::AiTools
