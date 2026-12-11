// agent_harness.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Headless harness that drives the REAL AgentSession (the agent loop used by
// the editor panel) against the real DeepSeek API and the real project tools,
// so the whole feature can be exercised without the GUI.

#include "backend/openai_compatible_backend.hpp"
#include "agent/agent_session.hpp"
#include "agent/tool_registry.hpp"
#include "tools/nau_ai_tools.hpp"

#include <QCoreApplication>
#include <QTimer>

#include <iostream>
#include <memory>
#include <string>


int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);

    // args: apiKey model caBundlePath projectRoot task [accept|reject]
    const std::string apiKey = argc > 1 ? argv[1] : "";
    const std::string model = argc > 2 ? argv[2] : "deepseek-chat";
    const std::string caBundlePath = argc > 3 ? argv[3] : "";
    const std::string projectRoot = argc > 4 ? argv[4] : "";
    const std::string task = argc > 5 ? argv[5] : "Say hello in one word.";
    const bool autoAccept = (argc <= 6) || (std::string(argv[6]) != "reject");

    if (apiKey.empty()) {
        std::cerr << "usage: NauAIAssistantAgentHarness <apiKey> <model> <caBundlePath> <projectRoot> <task> [accept|reject]\n";
        return 2;
    }

    auto registry = std::make_shared<ToolRegistry>();
    Nau::AiTools::registerReadProjectFileTool(*registry, projectRoot);
    Nau::AiTools::registerWriteProjectFileTool(*registry, projectRoot);
    Nau::AiTools::registerListFilesTool(*registry, projectRoot);
    Nau::AiTools::registerAskUserTool(*registry);

    AgentBackendConfig config;
    config.baseUrl = "https://api.deepseek.com";
    config.apiKey = apiKey;
    config.model = model;
    config.caBundlePath = caBundlePath;

    auto backend = std::make_unique<OpenAiCompatibleBackend>(config);
    auto session = std::make_unique<AgentSession>(std::move(backend), registry, &app);

    // Optional 7th argument: persistence file path (to test history persistence).
    if (argc > 7 && argv[7] != nullptr && argv[7][0] != '\0') {
        session->setPersistencePath(argv[7]);
        std::cout << "PERSISTENCE: " << argv[7] << " (loaded " << session->history().size() << " messages)\n";
    }

    int exitCode = 1;

    QObject::connect(session.get(), &AgentSession::eventTurnStarted, []() {
        std::cout << "\n=== TURN STARTED ===\n";
    });

    QObject::connect(session.get(), &AgentSession::eventStreamDelta, [](const QString& text) {
        std::cout << text.toStdString();
        std::cout.flush();
    });

    QObject::connect(session.get(), &AgentSession::eventQuestionRequested,
        [session = session.get()](const QString& questionsJson) {
            std::cout << "\n[QUESTION REQUESTED] " << questionsJson.toStdString() << "\n";
            // Auto-answer each question with the first option / a placeholder.
            session->resolveQuestion(QStringList{QStringLiteral("content/level_setup.json")});
        });

    QObject::connect(session.get(), &AgentSession::eventToolResultAdded, [](const QString& name, const QString& summary) {
        std::cout << "\n[TOOL RESULT " << name.toStdString() << "] " << summary.toStdString() << "\n";
    });

    QObject::connect(session.get(), &AgentSession::eventConfirmRequested,
        [session = session.get(), autoAccept](const QString& name, const QString& arguments) {
            std::cout << "\n[CONFIRM REQUESTED] " << name.toStdString() << "\n    args=" << arguments.toStdString() << "\n";
            std::cout << "    -> " << (autoAccept ? "ACCEPT" : "REJECT") << "\n";
            session->resolveConfirmation(autoAccept);
        });

    QObject::connect(session.get(), &AgentSession::eventTurnFinished, [&app, &exitCode](const QString&) {
        std::cout << "\n=== TURN FINISHED ===\n";
        exitCode = 0;
        app.quit();
    });

    QObject::connect(session.get(), &AgentSession::eventError, [&app, &exitCode](const QString& message) {
        std::cout << "\n=== ERROR === " << message.toStdString() << "\n";
        exitCode = 1;
        app.quit();
    });

    QTimer::singleShot(300000, &app, [&app, &exitCode]() {
        std::cout << "\n=== TIMEOUT ===\n";
        exitCode = 1;
        app.quit();
    });

    QTimer::singleShot(0, [session = session.get(), task]() {
        std::cout << "TASK: " << task << "\n";
        session->sendUserMessage(task);
    });

    return app.exec() == 0 ? exitCode : exitCode;
}
