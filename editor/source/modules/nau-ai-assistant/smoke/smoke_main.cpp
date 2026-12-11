// smoke_main.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Standalone smoke test that verifies the module without the GUI:
//   Phase 1 (local)   - the real file tools against a real project directory.
//   Phase 2 (network) - the full agent loop against the real DeepSeek API:
//                       the model requests read_project_file, we execute it
//                       with the real ToolRegistry and feed the result back.

#include "backend/openai_compatible_backend.hpp"
#include "agent/tool_registry.hpp"
#include "tools/nau_ai_tools.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>


namespace
{
    struct TurnResult
    {
        bool done = false;
        std::string assistantText;
        std::vector<ToolCall> toolCalls;
        std::string error;
    };


    void runTurn(OpenAiCompatibleBackend& backend,
                 const AgentHistory& history,
                 const std::vector<ToolDefinition>& tools,
                 TurnResult& result)
    {
        std::mutex mutex;
        std::condition_variable cv;

        backend.sendTurn(history, tools, [&](const AgentEvent& event) {
            std::lock_guard<std::mutex> lock(mutex);
            switch (event.type) {
                case AgentEvent::Type::TokenDelta:
                    result.assistantText += event.text;
                    break;
                case AgentEvent::Type::ToolCallRequest:
                    result.toolCalls = event.toolCalls;
                    break;
                case AgentEvent::Type::MessageComplete:
                    result.done = true;
                    cv.notify_all();
                    break;
                case AgentEvent::Type::Error:
                    result.error = event.errorMessage;
                    result.done = true;
                    cv.notify_all();
                    break;
            }
        });

        std::unique_lock<std::mutex> lock(mutex);
        cv.wait_for(lock, std::chrono::seconds(150), [&]() { return result.done; });
    }


    std::string serializeToolCall(const ToolCall& call)
    {
        QJsonObject function;
        function["name"] = QString::fromStdString(call.name);
        function["arguments"] = QString::fromStdString(call.argumentsJson);
        QJsonObject obj;
        obj["id"] = QString::fromStdString(call.id);
        obj["type"] = "function";
        obj["function"] = function;
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)).toStdString();
    }


    bool testLocalFileTools(const std::string& projectRoot)
    {
        ToolRegistry registry;
        Nau::AiTools::registerReadProjectFileTool(registry, projectRoot);
        Nau::AiTools::registerWriteProjectFileTool(registry, projectRoot);

        // Read a real file.
        ToolCall readCall;
        readCall.id = "local_read";
        readCall.name = "read_project_file";
        readCall.argumentsJson = R"json({"path":"CMakeLists.txt"})json";
        const ToolResult readResult = registry.execute(readCall);
        std::cout << "[local] read CMakeLists.txt: isError=" << readResult.isError
                  << " chars=" << readResult.content.size() << "\n";
        if (readResult.isError) {
            std::cout << "[local] read error: " << readResult.content << "\n";
            return false;
        }

        // Write a temp file, read it back, remove it.
        const std::string tmpRel = "content/_smoke_tmp.txt";
        ToolCall writeCall;
        writeCall.id = "local_write";
        writeCall.name = "write_project_file";
        writeCall.argumentsJson = R"json({"path":"content/_smoke_tmp.txt","content":"smoke-test-line"})json";
        const ToolResult writeResult = registry.execute(writeCall);
        std::cout << "[local] write " << tmpRel << ": isError=" << writeResult.isError << "\n";
        if (writeResult.isError) {
            std::cout << "[local] write error: " << writeResult.content << "\n";
            return false;
        }

        ToolCall readBackCall;
        readBackCall.id = "local_readback";
        readBackCall.name = "read_project_file";
        readBackCall.argumentsJson = R"json({"path":"content/_smoke_tmp.txt"})json";
        const ToolResult readBackResult = registry.execute(readBackCall);
        const bool readBackOk = !readBackResult.isError && readBackResult.content.find("smoke-test-line") != std::string::npos;
        std::cout << "[local] readback: ok=" << readBackOk << "\n";

        // Cleanup.
        const QString absPath = QString::fromStdString(projectRoot) + "/" + QString::fromStdString(tmpRel);
        QFile::remove(absPath);
        std::cout << "[local] cleaned up " << tmpRel << "\n";

        return readBackOk;
    }
}  // namespace


int main(int argc, char** argv)
{
    AgentBackendConfig config;
    config.baseUrl = "https://api.deepseek.com";
    config.apiKey = argc > 1 ? argv[1] : "";
    config.model = argc > 2 ? argv[2] : "deepseek-chat";
    config.timeoutSeconds = 120;
    config.caBundlePath = argc > 3 ? argv[3] : "";
    const std::string projectRoot = argc > 4 ? argv[4] : "";

    if (config.apiKey.empty()) {
        std::cerr << "usage: NauAIAssistantSmokeTest <apiKey> [model] [caBundlePath] [projectRoot]\n";
        return 2;
    }

    bool ok = true;

    // Phase 1: local file tools.
    if (!projectRoot.empty()) {
        ok = testLocalFileTools(projectRoot) && ok;
    } else {
        std::cout << "[local] skipped (no project root)\n";
    }

    // Phase 2: full agent loop against the real API using the real registry.
    ToolRegistry registry;
    Nau::AiTools::registerReadProjectFileTool(registry, projectRoot);
    const std::vector<ToolDefinition> tools = registry.definitions();

    OpenAiCompatibleBackend backend(config);

    AgentHistory history;
    AgentMessage systemMessage;
    systemMessage.role = AgentMessage::Role::System;
    systemMessage.content = "You are a test assistant inside a game editor. Use tools when asked.";
    history.push_back(systemMessage);

    AgentMessage userMessage;
    userMessage.role = AgentMessage::Role::User;
    userMessage.content = "Use the read_project_file tool to read the file CMakeLists.txt, then tell me one interesting thing about it.";
    history.push_back(userMessage);

    TurnResult turn1;
    runTurn(backend, history, tools, turn1);
    std::cout << "[net] turn1.text=[" << turn1.assistantText << "] toolCalls=" << turn1.toolCalls.size() << "\n";
    if (!turn1.error.empty()) {
        std::cout << "[net] turn1.ERROR: " << turn1.error << "\n";
    }

    if (turn1.toolCalls.empty()) {
        std::cout << "SMOKE TEST FAILED (model did not request the tool)\n";
        return 1;
    }

    // Execute the requested tool locally.
    AgentMessage assistantMsg;
    assistantMsg.role = AgentMessage::Role::Assistant;
    assistantMsg.content = turn1.assistantText;
    for (const auto& call : turn1.toolCalls) {
        assistantMsg.toolCallsJson.push_back(serializeToolCall(call));
        const ToolResult toolResult = registry.execute(call);
        std::cout << "[net] executed " << call.name << ": isError=" << toolResult.isError
                  << " chars=" << toolResult.content.size() << "\n";

        AgentMessage toolMsg;
        toolMsg.role = AgentMessage::Role::Tool;
        toolMsg.toolCallId = toolResult.toolCallId.empty() ? call.id : toolResult.toolCallId;
        toolMsg.toolName = call.name;
        toolMsg.content = toolResult.content;
        history.push_back(assistantMsg);
        history.push_back(toolMsg);
    }

    TurnResult turn2;
    runTurn(backend, history, {}, turn2);
    std::cout << "[net] turn2.text=[" << turn2.assistantText << "]\n";
    if (!turn2.error.empty()) {
        std::cout << "[net] turn2.ERROR: " << turn2.error << "\n";
    }

    ok = ok && turn1.done && turn2.done && turn1.error.empty() && turn2.error.empty() &&
         !turn2.assistantText.empty();

    std::cout << (ok ? "SMOKE TEST PASSED" : "SMOKE TEST FAILED") << "\n";
    return ok ? 0 : 1;
}
