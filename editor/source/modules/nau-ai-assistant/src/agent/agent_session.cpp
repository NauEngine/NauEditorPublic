// agent_session.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "agent_session.hpp"

#include "agent/session_store.hpp"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QMetaObject>


namespace
{
    std::string serializeToolCall(const ToolCall& call)
    {
        QJsonObject function;
        function["name"] = QString::fromStdString(call.name);
        function["arguments"] = QString::fromStdString(call.argumentsJson);

        QJsonObject callObj;
        callObj["id"] = QString::fromStdString(call.id);
        callObj["type"] = "function";
        callObj["function"] = function;

        return QString::fromUtf8(QJsonDocument(callObj).toJson(QJsonDocument::Compact)).toStdString();
    }

    std::string defaultSystemPrompt()
    {
        return "You are an AI assistant integrated into NauEditor, a game editor. "
               "Help the user develop their game. You have access to tools that let you "
               "read project files, write project files (with user confirmation), inspect "
               "the current selection, query the scene and read the build log. "
               "Always rely on tool results when talking about the project. "
               "Use tools instead of guessing. Be concise and practical. "
               "When you propose creating or changing a file, call write_project_file right away "
               "instead of only describing the change; the user will confirm it via the UI. "
               "After editing code, propose to build the project with build_project so the "
               "changes can be verified; then read get_build_log and fix any errors. "
               "If the task is ambiguous or a decision belongs to the user (paths, formats, "
               "counts), call ask_user instead of guessing. Ask at most 2-4 short questions per call. "
               "To change the scene (move, create, delete objects or set their properties) use the "
               "scene_* tools; never edit scene files on disk for that - the loaded scene state "
               "wins over file edits and will overwrite them. To move an object always call "
               "scene_move_object with the target coordinates. "
               "Always respond in the same language the user writes in: if the user writes "
               "in Russian, answer in Russian; if in English, answer in English, and so on.";
    }
}  // namespace


// ** AgentSession

AgentSession::AgentSession(std::unique_ptr<IAgentBackend> backend, std::shared_ptr<ToolRegistry> registry, QObject* parent)
    : QObject(parent)
    , m_backend(std::move(backend))
    , m_registry(std::move(registry))
    , m_context()
{
    m_systemPrompt = defaultSystemPrompt();

    AgentMessage systemMessage;
    systemMessage.role = AgentMessage::Role::System;
    systemMessage.content = m_systemPrompt;
    m_history.push_back(std::move(systemMessage));
}

AgentSession::~AgentSession()
{
    cancel();
}

void AgentSession::setSystemPrompt(const std::string& prompt)
{
    m_systemPrompt = prompt;
    if (!m_history.empty() && m_history.front().role == AgentMessage::Role::System) {
        m_history.front().content = prompt;
    }
}

void AgentSession::setEditorLanguage(const std::string& lang)
{
    if (lang.empty()) {
        return;
    }
    m_systemPrompt += "\nThe editor UI language is " + lang + ".";
    if (!m_history.empty() && m_history.front().role == AgentMessage::Role::System) {
        m_history.front().content = m_systemPrompt;
    }
}

void AgentSession::setTokenLimit(size_t tokenLimit)
{
    m_context.setTokenLimit(tokenLimit);
}

void AgentSession::setBackendConfig(const AgentBackendConfig& config)
{
    if (m_backend) {
        m_backend->setConfig(config);
    }
}

void AgentSession::setPersistencePath(const std::string& path)
{
    m_persistencePath = path;
    if (path.empty()) {
        return;
    }

    AgentHistory loaded = SessionStore::loadHistory(path);
    if (loaded.empty()) {
        return;
    }

    // Ensure a leading system prompt is present in the restored history.
    if (loaded.front().role != AgentMessage::Role::System) {
        AgentMessage systemMessage;
        systemMessage.role = AgentMessage::Role::System;
        systemMessage.content = m_systemPrompt;
        loaded.insert(loaded.begin(), std::move(systemMessage));
    }

    m_history = std::move(loaded);
    persistHistory();
}

void AgentSession::persistHistory()
{
    if (!m_persistencePath.empty()) {
        SessionStore::saveHistory(m_persistencePath, m_history);
    }
}

void AgentSession::sendUserMessage(const std::string& text)
{
    if (m_busy) {
        return;
    }

    AgentMessage userMessage;
    userMessage.role = AgentMessage::Role::User;
    userMessage.content = text;
    m_history.push_back(std::move(userMessage));
    persistHistory();

    m_busy = true;
    m_iterations = 0;
    m_streamBuffer.clear();
    m_pendingToolCalls.clear();
    m_pendingToolIndex = 0;
    m_confirmPending = false;

    emit eventTurnStarted();
    startTurn();
}

void AgentSession::cancel()
{
    if (m_backend) {
        m_backend->cancel();
    }
}

void AgentSession::resetHistory()
{
    cancel();
    m_history.clear();
    m_streamBuffer.clear();
    m_pendingToolCalls.clear();
    m_pendingToolIndex = 0;
    m_confirmPending = false;
    m_busy = false;
    m_iterations = 0;

    AgentMessage systemMessage;
    systemMessage.role = AgentMessage::Role::System;
    systemMessage.content = m_systemPrompt;
    m_history.push_back(std::move(systemMessage));
}

void AgentSession::resolveConfirmation(bool approved)
{
    if (!m_confirmPending) {
        return;
    }

    m_confirmPending = false;
    const ToolCall call = m_confirmingCall;

    if (approved) {
        executeToolCall(call);
    } else {
        ToolResult result;
        result.toolCallId = call.id;
        result.isError = true;
        result.content = "User rejected the action.";
        appendToolResult(call, result);
        emit eventToolResultAdded(QString::fromStdString(call.name), QStringLiteral("Rejected by user"), QStringLiteral("Rejected by user"));
    }

    ++m_pendingToolIndex;
    executePendingToolCalls();
}

void AgentSession::resolveQuestion(const QStringList& answers)
{
    if (!m_questionPending) {
        return;
    }

    m_questionPending = false;
    const ToolCall call = m_pendingQuestionCall;

    std::string summary;
    if (answers.isEmpty()) {
        summary = "User declined to answer.";
    } else {
        const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(call.argumentsJson));
        const QJsonArray questions = doc.isObject() ? doc.object().value("questions").toArray() : QJsonArray();
        for (int i = 0; i < questions.size() && i < answers.size(); ++i) {
            const QString question = questions.at(i).toObject().value("question").toString();
            summary += "Q: " + question.toStdString() + " -> A: " + answers.at(i).toStdString() + "\n";
        }
    }

    ToolResult result;
    result.toolCallId = call.id;
    result.content = summary;
    result.summary = "answered";

    appendToolResult(call, result);
    emit eventToolResultAdded(QString::fromStdString(call.name), QStringLiteral("answered"), QString::fromStdString(summary));

    ++m_pendingToolIndex;
    executePendingToolCalls();
}

const AgentHistory& AgentSession::history() const
{
    return m_history;
}

bool AgentSession::isBusy() const
{
    return m_busy;
}

void AgentSession::startTurn()
{
    if (++m_iterations > MaxIterations) {
        m_busy = false;
        emit eventError(QStringLiteral("Agent loop limit reached. The request was stopped."));
        return;
    }

    if (m_context.apply(m_history)) {
        emit eventContextCompacted(QStringLiteral("Context was compacted to fit the token limit."));
    }

    m_backend->sendTurn(m_history, m_registry->definitions(), [this](const AgentEvent& event) {
        handleBackendEvent(event);
    });
}

void AgentSession::handleBackendEvent(AgentEvent event)
{
    // Network thread -> UI thread.
    QMetaObject::invokeMethod(this, [this, event = std::move(event)]() mutable {
        processEvent(std::move(event));
    }, Qt::QueuedConnection);
}

void AgentSession::processEvent(AgentEvent event)
{
    if (!m_busy) {
        return;
    }

    switch (event.type) {
        case AgentEvent::Type::TokenDelta:
            m_streamBuffer += event.text;
            emit eventStreamDelta(QString::fromStdString(event.text));
            break;

        case AgentEvent::Type::ToolCallRequest: {
            m_pendingToolCalls = std::move(event.toolCalls);
            m_pendingToolIndex = 0;

            appendAssistantMessage(m_streamBuffer, m_pendingToolCalls);
            m_streamBuffer.clear();

            executePendingToolCalls();
            break;
        }

        case AgentEvent::Type::MessageComplete: {
            appendAssistantMessage(m_streamBuffer, {});
            m_streamBuffer.clear();

            m_busy = false;
            emit eventTurnFinished(QString::fromStdString(m_history.back().content));
            break;
        }

        case AgentEvent::Type::Error: {
            m_busy = false;
            m_streamBuffer.clear();
            emit eventError(QString::fromStdString(event.errorMessage));
            break;
        }
    }
}

void AgentSession::appendAssistantMessage(const std::string& content, const std::vector<ToolCall>& toolCalls)
{
    AgentMessage assistantMessage;
    assistantMessage.role = AgentMessage::Role::Assistant;
    assistantMessage.content = content;
    for (const auto& call : toolCalls) {
        assistantMessage.toolCallsJson.push_back(serializeToolCall(call));
    }
    m_history.push_back(std::move(assistantMessage));
    persistHistory();
}

void AgentSession::executePendingToolCalls()
{
    while (m_pendingToolIndex < m_pendingToolCalls.size()) {
        const ToolCall& call = m_pendingToolCalls[m_pendingToolIndex];

        if (m_registry->isQuestion(call.name)) {
            m_questionPending = true;
            m_pendingQuestionCall = call;
            emit eventQuestionRequested(QString::fromStdString(call.argumentsJson));
            return;
        }

        if (m_registry->requiresConfirm(call.name)) {
            m_confirmPending = true;
            m_confirmingCall = call;
            emit eventConfirmRequested(QString::fromStdString(call.name), QString::fromStdString(call.argumentsJson));
            return;
        }

        executeToolCall(call);
        ++m_pendingToolIndex;
    }

    startTurn();
}

void AgentSession::executeToolCall(const ToolCall& call)
{
    ToolResult result = m_registry->execute(call);
    appendToolResult(call, result);

    // Emit the short summary (fallback: first line of the full result) plus the full content.
    QString summary = QString::fromStdString(result.summary);
    if (summary.isEmpty()) {
        summary = QString::fromStdString(result.content).section('\n', 0, 0).trimmed();
    }
    emit eventToolResultAdded(QString::fromStdString(call.name), summary, QString::fromStdString(result.content));
}

void AgentSession::appendToolResult(const ToolCall& call, const ToolResult& result)
{
    AgentMessage toolMessage;
    toolMessage.role = AgentMessage::Role::Tool;
    toolMessage.toolCallId = result.toolCallId.empty() ? call.id : result.toolCallId;
    toolMessage.toolName = call.name;
    toolMessage.content = result.content;
    toolMessage.summary = result.summary;
    m_history.push_back(std::move(toolMessage));
    persistHistory();
}
