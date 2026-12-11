// i_agent_backend.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Transport-agnostic backend interface for the AI assistant agent.
// The UI and the agent loop communicate with the LLM only through this interface,
// so a harness backend (ACP over stdio) can be added later without touching the core.

#pragma once

#include <functional>
#include <string>
#include <vector>


// ** AgentMessage

struct AgentMessage
{
    enum class Role
    {
        System,
        User,
        Assistant,
        Tool,
    };

    Role role = Role::User;
    std::string content;
    std::string toolCallId;  // Only used for Role::Tool.
    std::string toolName;    // Only used for Role::Tool.
    std::string summary;     // Short human-readable summary (tool results), used by the UI.

    // Set when a tool result has been truncated by the context manager; prevents
    // re-trimming already-trimmed results (idempotent compaction).
    bool toolResultTrimmed = false;

    // Tool calls requested by the assistant message. Kept here so that the loop
    // can correlate tool results with the originating assistant message.
    std::vector<std::string> toolCallsJson;
};

using AgentHistory = std::vector<AgentMessage>;


// ** AgentBackendConfig
//
// Generic connection settings shared by HTTP-based LLM backends.

struct AgentBackendConfig
{
    std::string baseUrl;
    std::string apiKey;
    std::string model;
    int timeoutSeconds = 300;

    // Sampling temperature sent with each request (quality preset from the panel).
    double temperature = 0.7;

    // Optional path to a CA bundle used for TLS verification. When empty,
    // libcurl's default certificate lookup is used.
    std::string caBundlePath;
};


// ** ToolDefinition
//
// Description of a tool the model is allowed to call. The parameter schema is a
// JSON Schema object serialized to a string (kept transport-agnostic).

struct ToolDefinition
{
    std::string name;
    std::string description;
    std::string parametersJsonSchema;  // JSON Schema object.
    bool requiresConfirm = false;

    // When true, the tool is an "ask_user" style question tool: the agent loop
    // pauses and shows a question card instead of executing a normal tool.
    bool isQuestion = false;
};


// ** ToolCall

struct ToolCall
{
    std::string id;
    std::string name;
    std::string argumentsJson;
};


// ** ToolResult

struct ToolResult
{
    std::string toolCallId;
    std::string content;
    std::string summary;   // Short human-readable summary for the chat UI.
    bool isError = false;
};


// ** AgentEvent
//
// Events streamed by a backend for a single turn.

struct AgentEvent
{
    enum class Type
    {
        TokenDelta,        // A chunk of assistant text. Payload in text.
        ToolCallRequest,   // The model requested tool calls. Payload in toolCalls.
        MessageComplete,   // The assistant turn is finished. Payload in text.
        Error,             // A turn failed. Payload in errorMessage.
    };

    Type type = Type::MessageComplete;
    std::string text;             // For TokenDelta / MessageComplete.
    std::string errorMessage;     // For Error.
    std::vector<ToolCall> toolCalls;  // For ToolCallRequest.
};


// ** IAgentBackend

class IAgentBackend
{
public:
    virtual ~IAgentBackend() = default;

    // Updates the connection settings. Must be thread-safe.
    virtual void setConfig(const AgentBackendConfig& config) = 0;

    // Starts a single turn. The backend streams events by invoking onEvent;
    // it may do so on a background thread and must invoke it with exactly one
    // terminal event (MessageComplete or Error) at the end of the turn.
    virtual void sendTurn(const AgentHistory& history,
                          const std::vector<ToolDefinition>& tools,
                          std::function<void(const AgentEvent&)> onEvent) = 0;

    // Interrupts the turn in progress, if any.
    virtual void cancel() = 0;
};
