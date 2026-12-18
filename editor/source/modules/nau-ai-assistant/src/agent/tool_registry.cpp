// tool_registry.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "tool_registry.hpp"


// ** ToolRegistry

void ToolRegistry::registerTool(ToolDefinition definition, Executor executor)
{
    Entry entry;
    entry.definition = std::move(definition);
    entry.executor = std::move(executor);
    m_tools[entry.definition.name] = std::move(entry);
}

std::vector<ToolDefinition> ToolRegistry::definitions() const
{
    std::vector<ToolDefinition> result;
    result.reserve(m_tools.size());
    for (const auto& [name, entry] : m_tools) {
        result.push_back(entry.definition);
    }
    return result;
}

bool ToolRegistry::hasTool(const std::string& name) const
{
    return m_tools.find(name) != m_tools.end();
}

bool ToolRegistry::requiresConfirm(const std::string& name) const
{
    const auto it = m_tools.find(name);
    return it != m_tools.end() && it->second.definition.requiresConfirm;
}

bool ToolRegistry::isQuestion(const std::string& name) const
{
    const auto it = m_tools.find(name);
    return it != m_tools.end() && it->second.definition.isQuestion;
}

ToolResult ToolRegistry::execute(const ToolCall& call)
{
    const auto it = m_tools.find(call.name);
    if (it == m_tools.end()) {
        ToolResult result;
        result.toolCallId = call.id;
        result.isError = true;
        result.content = "Unknown tool: " + call.name;
        return result;
    }

    ToolResult result = it->second.executor(call.argumentsJson);
    if (result.toolCallId.empty()) {
        result.toolCallId = call.id;
    }
    return result;
}
