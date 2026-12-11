// nau_ai_assistant_module.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_assistant.hpp"

#include "nau/module/module.h"
#include "nau/nau_editor_plugin_manager.hpp"


// ** NauAIAssistantModule

struct NauAIAssistantModule : public nau::IModule
{
    nau::string getModuleName() override
    {
        return "NauAIAssistantModule";
    }

    void initialize() override
    {
        Nau::EditorServiceProvider().addClass<NauAIAssistant>();
    }

    void deinitialize() override
    {
    }

    void postInit() override
    {
    }
};

IMPLEMENT_MODULE(NauAIAssistantModule);
