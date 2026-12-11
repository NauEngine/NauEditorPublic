// tool_registry.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Registration and dispatch of editor tools. Pure logic, no Qt / network
// dependencies, so it can be unit-tested in isolation.

#pragma once

#include "backend/i_agent_backend.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>


// ** ToolRegistry

class ToolRegistry
{
public:
    // Executor receives the raw arguments JSON string and returns the tool result.
    // Confirm-aware executors may return a result with isError == true and a
    // descriptive message when the action was rejected.
    using Executor = std::function<ToolResult(const std::string& argumentsJson)>;

    void registerTool(ToolDefinition definition, Executor executor);

    std::vector<ToolDefinition> definitions() const;
    bool hasTool(const std::string& name) const;
    bool requiresConfirm(const std::string& name) const;
    bool isQuestion(const std::string& name) const;

    // Dispatches a tool call. Returns an error result if the tool is unknown.
    ToolResult execute(const ToolCall& call);

private:
    struct Entry
    {
        ToolDefinition definition;
        Executor executor;
    };

private:
    std::unordered_map<std::string, Entry> m_tools;
};
