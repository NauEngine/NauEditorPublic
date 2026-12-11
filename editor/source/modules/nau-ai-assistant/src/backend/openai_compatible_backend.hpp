// openai_compatible_backend.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Direct OpenAI-compatible chat completions backend with SSE streaming over
// libcurl. Covers OpenAI, compatible clouds and local models (Ollama).

#pragma once

#include "backend/i_agent_backend.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>


// ** OpenAiCompatibleBackend

class OpenAiCompatibleBackend final : public IAgentBackend
{
public:
    explicit OpenAiCompatibleBackend(AgentBackendConfig config);
    ~OpenAiCompatibleBackend() override;

    void setConfig(const AgentBackendConfig& config) override;
    AgentBackendConfig config() const;

    void sendTurn(const AgentHistory& history,
                  const std::vector<ToolDefinition>& tools,
                  std::function<void(const AgentEvent&)> onEvent) override;

    void cancel() override;

    // Simple connectivity / key check. Returns an empty string on success or a
    // human-readable error otherwise.
    static std::string checkConnection(const AgentBackendConfig& config);

private:
    void runRequest(AgentHistory history,
                    std::vector<ToolDefinition> tools,
                    std::function<void(const AgentEvent&)> onEvent,
                    std::shared_ptr<std::atomic<bool>> cancelled);

private:
    mutable std::mutex m_configMutex;
    AgentBackendConfig m_config;

    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancelled;};
