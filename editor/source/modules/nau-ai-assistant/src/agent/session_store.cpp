// session_store.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "session_store.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>


namespace
{
    const char* roleToString(AgentMessage::Role role)
    {
        switch (role) {
            case AgentMessage::Role::System: return "system";
            case AgentMessage::Role::User: return "user";
            case AgentMessage::Role::Assistant: return "assistant";
            case AgentMessage::Role::Tool: return "tool";
        }
        return "user";
    }

    AgentMessage::Role roleFromString(const QString& value)
    {
        if (value == QLatin1String("system")) {
            return AgentMessage::Role::System;
        }
        if (value == QLatin1String("assistant")) {
            return AgentMessage::Role::Assistant;
        }
        if (value == QLatin1String("tool")) {
            return AgentMessage::Role::Tool;
        }
        return AgentMessage::Role::User;
    }
}  // namespace


// ** SessionStore

bool SessionStore::saveHistory(const std::string& filePath, const AgentHistory& history)
{
    if (filePath.empty()) {
        return false;
    }

    QJsonArray messages;
    for (const auto& message : history) {
        QJsonObject obj;
        obj["role"] = QLatin1String(roleToString(message.role));
        obj["content"] = QString::fromStdString(message.content);

        if (!message.toolCallId.empty()) {
            obj["toolCallId"] = QString::fromStdString(message.toolCallId);
        }
        if (!message.toolName.empty()) {
            obj["toolName"] = QString::fromStdString(message.toolName);
        }
        if (!message.summary.empty()) {
            obj["summary"] = QString::fromStdString(message.summary);
        }
        if (!message.toolCallsJson.empty()) {
            QJsonArray calls;
            for (const auto& rawCall : message.toolCallsJson) {
                calls.append(QString::fromStdString(rawCall));
            }
            obj["toolCalls"] = calls;
        }
        if (message.toolResultTrimmed) {
            obj["toolResultTrimmed"] = true;
        }

        messages.append(obj);
    }

    QJsonObject root;
    root["messages"] = messages;

    const QFileInfo info(QString::fromStdString(filePath));
    if (!info.dir().exists()) {
        QDir().mkpath(info.dir().absolutePath());
    }

    QFile file(QString::fromStdString(filePath));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }

    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    file.write(data);
    file.close();
    return true;
}

AgentHistory SessionStore::loadHistory(const std::string& filePath)
{
    AgentHistory history;
    if (filePath.empty()) {
        return history;
    }

    QFile file(QString::fromStdString(filePath));
    if (!file.open(QIODevice::ReadOnly)) {
        return history;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!doc.isObject()) {
        return history;
    }

    const QJsonArray messages = doc.object().value("messages").toArray();
    for (const auto& value : messages) {
        const QJsonObject obj = value.toObject();

        AgentMessage message;
        message.role = roleFromString(obj.value("role").toString());
        message.content = obj.value("content").toString().toStdString();
        message.toolCallId = obj.value("toolCallId").toString().toStdString();
        message.toolName = obj.value("toolName").toString().toStdString();
        message.summary = obj.value("summary").toString().toStdString();
        message.toolResultTrimmed = obj.value("toolResultTrimmed").toBool(false);

        const QJsonArray calls = obj.value("toolCalls").toArray();
        for (const auto& call : calls) {
            message.toolCallsJson.push_back(call.toString().toStdString());
        }

        history.push_back(std::move(message));
    }

    return history;
}
