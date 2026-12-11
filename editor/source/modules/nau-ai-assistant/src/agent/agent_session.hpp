// agent_session.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// The agent loop: keeps the conversation history, feeds turns to the backend,
// executes requested tools and continues until the model produces a final answer.

#pragma once

#include "backend/i_agent_backend.hpp"
#include "agent/context_manager.hpp"
#include "agent/tool_registry.hpp"

#include <QObject>
#include <QString>

#include <memory>
#include <string>
#include <vector>


// ** AgentSession

class AgentSession : public QObject
{
    Q_OBJECT

public:
    AgentSession(std::unique_ptr<IAgentBackend> backend, std::shared_ptr<ToolRegistry> registry, QObject* parent = nullptr);
    ~AgentSession() override;

    void setSystemPrompt(const std::string& prompt);
    void setTokenLimit(size_t tokenLimit);
    void setBackendConfig(const AgentBackendConfig& config);

    // Appends the editor UI language hint to the system prompt (fallback for
    // answering in the editor's language).
    void setEditorLanguage(const std::string& lang);

    // Enables persistence of the conversation history to the given JSON file.
    // If the file already exists, its history is loaded (replacing the current one).
    void setPersistencePath(const std::string& path);

    void sendUserMessage(const std::string& text);
    void cancel();
    void resetHistory();
    void resolveConfirmation(bool approved);
    void resolveQuestion(const QStringList& answers);

    const AgentHistory& history() const;
    bool isBusy() const;

signals:
    void eventTurnStarted();
    void eventStreamDelta(const QString& text);
    void eventTurnFinished(const QString& text);
    void eventError(const QString& message);
    void eventConfirmRequested(const QString& toolName, const QString& description);
    void eventToolResultAdded(const QString& toolName, const QString& summary, const QString& details);
    void eventQuestionRequested(const QString& questionsJson);
    void eventContextCompacted(const QString& info);

private:
    void startTurn();
    void handleBackendEvent(AgentEvent event);
    void processEvent(AgentEvent event);
    void appendAssistantMessage(const std::string& content, const std::vector<ToolCall>& toolCalls);
    void executePendingToolCalls();
    void executeToolCall(const ToolCall& call);
    void appendToolResult(const ToolCall& call, const ToolResult& result);
    void persistHistory();

private:
    static constexpr int MaxIterations = 10;

    std::unique_ptr<IAgentBackend> m_backend;
    std::shared_ptr<ToolRegistry> m_registry;
    ContextManager m_context;
    AgentHistory m_history;
    std::string m_systemPrompt;
    std::string m_persistencePath;

    std::string m_streamBuffer;
    std::vector<ToolCall> m_pendingToolCalls;
    size_t m_pendingToolIndex = 0;
    bool m_confirmPending = false;
    ToolCall m_confirmingCall;
    bool m_questionPending = false;
    ToolCall m_pendingQuestionCall;

    bool m_busy = false;
    int m_iterations = 0;
};
