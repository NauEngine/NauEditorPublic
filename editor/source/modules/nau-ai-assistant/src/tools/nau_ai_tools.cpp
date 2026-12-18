// nau_ai_tools.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"


// ** Nau::AiTools

namespace Nau::AiTools
{
    void registerAllTools(ToolRegistry& registry, const std::string& projectRoot, NauEditorInterface* mainEditor)
    {
        registerReadProjectFileTool(registry, projectRoot);
        registerWriteProjectFileTool(registry, projectRoot);
        registerListFilesTool(registry, projectRoot);
        registerSelectionInfoTool(registry);
        registerSceneQueryTool(registry);
        registerBuildLogTool(registry);
        registerRuntimeLogTool(registry);
        registerPlayGameTool(registry, mainEditor);
        registerStopGameTool(registry, mainEditor);
        registerAskUserTool(registry);
        registerSceneCreateObjectTool(registry);
        registerSceneDeleteObjectTool(registry);
        registerSceneSetPropertyTool(registry);
        registerSceneMoveObjectTool(registry);
        registerCreateComponentTool(registry, projectRoot);
        registerReadEngineApiTool(registry);
    }
}  // namespace Nau::AiTools
