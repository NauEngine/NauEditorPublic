// ask_user_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// The "ask_user" tool lets the model ask clarifying questions instead of
// guessing. It is not executed like a normal tool: the agent loop pauses and a
// question card is shown to the user.

#include "nau_ai_tools.hpp"


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "questions": {
                "type": "array",
                "description": "Up to 4 clarifying questions",
                "items": {
                    "type": "object",
                    "properties": {
                        "question": {"type": "string"},
                        "options": {"type": "array", "items": {"type": "string"}}
                    },
                    "required": ["question"]
                }
            }
        },
        "required": ["questions"]
    })json";
}  // namespace


namespace Nau::AiTools
{
    void registerAskUserTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "ask_user";
        definition.description = "Asks the user up to 4 short clarifying questions (with optional single-select "
                                 "options) when the task is ambiguous. The user answers via a card in the UI.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;
        definition.isQuestion = true;

        // The executor is never invoked for question tools (the agent loop pauses
        // and shows a card instead); it is here only for completeness.
        ToolRegistry::Executor executor = [](const std::string&) {
            ToolResult result;
            result.content = "Question asked.";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
