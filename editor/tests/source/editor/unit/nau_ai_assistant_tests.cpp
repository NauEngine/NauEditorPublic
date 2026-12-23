// nau_ai_assistant_tests.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Unit tests for the pure logic of the AI assistant module: SSE parsing,
// context management and tool dispatch.

#include "backend/i_agent_backend.hpp"
#include "backend/request_builder.hpp"
#include "backend/sse_parser.hpp"
#include "agent/context_manager.hpp"
#include "agent/session_store.hpp"
#include "agent/tool_registry.hpp"
#include "ui/profile_store.hpp"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QSettings>

#include <string>
#include <vector>


// ** SseParser tests

TEST(SseParserTests, singleEvent)
{
    SseParser parser;
    const auto events = parser.feed("data: hello\n\n");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "hello");
}

TEST(SseParserTests, eventSplitAcrossChunks)
{
    SseParser parser;
    auto events = parser.feed("da");
    EXPECT_TRUE(events.empty());
    events = parser.feed("ta: hel");
    EXPECT_TRUE(events.empty());
    events = parser.feed("lo\n\n");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "hello");
}

TEST(SseParserTests, multipleDataLinesAreJoined)
{
    SseParser parser;
    const auto events = parser.feed("data: line1\ndata: line2\n\n");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "line1\nline2");
}

TEST(SseParserTests, crlfLineEndings)
{
    SseParser parser;
    const auto events = parser.feed("data: value\r\n\r\n");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "value");
}

TEST(SseParserTests, commentsAndOtherFieldsIgnored)
{
    SseParser parser;
    const auto events = parser.feed(": comment\nid: 1\ndata: payload\n\n");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "payload");
}

TEST(SseParserTests, finishFlushesTrailingEvent)
{
    SseParser parser;
    auto events = parser.feed("data: no-terminator");
    EXPECT_TRUE(events.empty());
    events = parser.finish();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0], "no-terminator");
}


// ** ContextManager tests

TEST(ContextManagerTests, tokenEstimateIsCharsOverFour)
{
    EXPECT_EQ(ContextManager::estimateTokens(std::string(4, 'a')), 2u);
    EXPECT_EQ(ContextManager::estimateTokens(std::string(8, 'a')), 3u);
}

TEST(ContextManagerTests, trimToolResultsTruncatesLongResults)
{
    AgentHistory history;
    AgentMessage tool;
    tool.role = AgentMessage::Role::Tool;
    tool.toolName = "read_project_file";
    tool.content = std::string(5000, 'x');
    history.push_back(tool);

    const size_t trimmed = ContextManager::trimToolResults(history, 100);
    EXPECT_EQ(trimmed, 1u);
    EXPECT_LT(history[0].content.size(), 5000u);
}

TEST(ContextManagerTests, trimToolResultsIsIdempotent)
{
    AgentHistory history;
    AgentMessage tool;
    tool.role = AgentMessage::Role::Tool;
    tool.toolName = "read_project_file";
    tool.content = std::string(5000, 'x');
    history.push_back(tool);

    EXPECT_EQ(ContextManager::trimToolResults(history, 100), 1u);
    const std::string firstTrim = history[0].content;

    // A second pass must not change the message again (no nested headers).
    EXPECT_EQ(ContextManager::trimToolResults(history, 100), 0u);
    EXPECT_EQ(history[0].content, firstTrim);
}

TEST(ContextManagerTests, compactKeepsSystemPromptAndRecentMessages)
{
    AgentHistory history;
    AgentMessage system;
    system.role = AgentMessage::Role::System;
    system.content = "SYSTEM";
    history.push_back(system);

    for (int i = 0; i < 20; ++i) {
        AgentMessage user;
        user.role = AgentMessage::Role::User;
        user.content = "message " + std::to_string(i);
        history.push_back(user);
    }

    const size_t removed = ContextManager::compact(history, "SUMMARY", 5);
    EXPECT_GT(removed, 0u);
    EXPECT_EQ(history.front().role, AgentMessage::Role::System);
    EXPECT_EQ(history.front().content, "SYSTEM");
    // system + summary + 5 kept messages = 7
    EXPECT_EQ(history.size(), 7u);
    EXPECT_EQ(history.back().content, "message 19");
}

TEST(ContextManagerTests, applyActuallyShrinksHistoryWhenOverBudget)
{
    AgentHistory history;
    AgentMessage system;
    system.role = AgentMessage::Role::System;
    system.content = "SYSTEM";
    history.push_back(system);

    for (int i = 0; i < 40; ++i) {
        AgentMessage message;
        message.role = (i % 2 == 0) ? AgentMessage::Role::User : AgentMessage::Role::Assistant;
        message.content = std::string(400, 'a') + std::to_string(i);
        history.push_back(message);
    }

    ContextManager manager(1000);  // tiny budget, definitely exceeded
    const size_t before = manager.estimateTokens(history);
    ASSERT_GT(before, manager.tokenLimit());

    const bool modified = manager.apply(history);
    EXPECT_TRUE(modified);

    const size_t after = manager.estimateTokens(history);
    EXPECT_LT(after, before);  // compaction must genuinely reduce the history
    EXPECT_EQ(history.front().role, AgentMessage::Role::System);
}


// ** SessionStore tests

TEST(SessionStoreTests, saveAndLoadRoundTrip)
{
    AgentHistory history;

    AgentMessage system;
    system.role = AgentMessage::Role::System;
    system.content = "system prompt";
    history.push_back(system);

    AgentMessage user;
    user.role = AgentMessage::Role::User;
    user.content = "hello";
    history.push_back(user);

    AgentMessage assistant;
    assistant.role = AgentMessage::Role::Assistant;
    assistant.content = "hi there";
    assistant.toolCallsJson.push_back("{\"id\":\"call_1\"}");
    history.push_back(assistant);

    AgentMessage tool;
    tool.role = AgentMessage::Role::Tool;
    tool.toolCallId = "call_1";
    tool.toolName = "echo";
    tool.content = "result";
    history.push_back(tool);

    const std::string path = (QDir::tempPath() + "/nau_ai_session_roundtrip.json").toStdString();
    ASSERT_TRUE(SessionStore::saveHistory(path, history));

    const AgentHistory loaded = SessionStore::loadHistory(path);
    ASSERT_EQ(loaded.size(), history.size());
    EXPECT_EQ(loaded[0].role, AgentMessage::Role::System);
    EXPECT_EQ(loaded[1].role, AgentMessage::Role::User);
    EXPECT_EQ(loaded[1].content, "hello");
    EXPECT_EQ(loaded[2].role, AgentMessage::Role::Assistant);
    ASSERT_EQ(loaded[2].toolCallsJson.size(), 1u);
    EXPECT_EQ(loaded[3].role, AgentMessage::Role::Tool);
    EXPECT_EQ(loaded[3].toolCallId, "call_1");
    EXPECT_EQ(loaded[3].toolName, "echo");

    QFile::remove(QString::fromStdString(path));
}

TEST(SessionStoreTests, loadMissingFileReturnsEmpty)
{
    const std::string path = (QDir::tempPath() + "/nau_ai_session_missing_12345.json").toStdString();
    const AgentHistory loaded = SessionStore::loadHistory(path);
    EXPECT_TRUE(loaded.empty());
}


// ** Request builder tests

TEST(RequestBuilderTests, emptyApiKeyProducesNoAuthorizationHeader)
{
    AgentBackendConfig config;
    config.apiKey = "";
    EXPECT_TRUE(buildAuthorizationHeader(config).empty());
}

TEST(RequestBuilderTests, apiKeyProducesAuthorizationHeader)
{
    AgentBackendConfig config;
    config.apiKey = "sk-test";
    EXPECT_EQ(buildAuthorizationHeader(config), "Authorization: Bearer sk-test");
}


// ** Profile store tests (pure QSettings logic, file-based)

namespace
{
    QString profileTempFile(const char* name)
    {
        return QDir::tempPath() + "/" + name;
    }
}

TEST(ProfileStoreTests, migrateLegacyCreatesDefaultProfile)
{
    const QString path = profileTempFile("nau_ai_profiles_migrate.ini");
    QFile::remove(path);

    QSettings settings(path, QSettings::IniFormat);
    settings.setValue("AiAssistant/BaseUrl", "https://api.deepseek.com");
    settings.setValue("AiAssistant/Model", "model-x");
    settings.setValue("AiAssistant/Quality", 2);

    const QString migratedId = Nau::AiProfiles::migrateLegacyKeys(settings);
    EXPECT_FALSE(migratedId.isEmpty());
    EXPECT_EQ(Nau::AiProfiles::activeProfileId(settings), migratedId);
    EXPECT_FALSE(settings.contains("AiAssistant/BaseUrl"));
    EXPECT_FALSE(settings.contains("AiAssistant/Model"));
    EXPECT_FALSE(settings.contains("AiAssistant/Quality"));

    const QVector<AiProfile> profiles = Nau::AiProfiles::loadProfiles(settings);
    ASSERT_EQ(profiles.size(), 1);
    EXPECT_EQ(profiles[0].name, QStringLiteral("DeepSeek"));  // derived from baseUrl
    EXPECT_EQ(profiles[0].baseUrl, QStringLiteral("https://api.deepseek.com"));
    EXPECT_EQ(profiles[0].model, QStringLiteral("model-x"));
    EXPECT_EQ(profiles[0].quality, 2);

    QFile::remove(path);
}

TEST(ProfileStoreTests, ensureDefaultProfilesCreatesDeepSeekAndOllama)
{
    const QString path = profileTempFile("nau_ai_profiles_defaults.ini");
    QFile::remove(path);

    QSettings settings(path, QSettings::IniFormat);
    Nau::AiProfiles::ensureDefaultProfiles(settings);

    const QVector<AiProfile> profiles = Nau::AiProfiles::loadProfiles(settings);
    ASSERT_GE(profiles.size(), 2);

    const AiProfile* deepseek = nullptr;
    const AiProfile* ollama = nullptr;
    for (const auto& profile : profiles) {
        if (profile.name == QStringLiteral("DeepSeek")) {
            deepseek = &profile;
        } else if (profile.name == QStringLiteral("Local Ollama")) {
            ollama = &profile;
        }
    }

    ASSERT_NE(deepseek, nullptr);
    ASSERT_NE(ollama, nullptr);
    EXPECT_EQ(deepseek->baseUrl, QStringLiteral("https://api.deepseek.com"));
    EXPECT_EQ(ollama->baseUrl, QStringLiteral("http://localhost:11434/v1"));

    // Active profile is set.
    EXPECT_FALSE(Nau::AiProfiles::activeProfileId(settings).isEmpty());

    QFile::remove(path);
}

TEST(ProfileStoreTests, upsertAndActiveSelection)
{
    const QString path = profileTempFile("nau_ai_profiles_upsert.ini");
    QFile::remove(path);

    QSettings settings(path, QSettings::IniFormat);

    AiProfile profile;
    profile.id = "id-1";
    profile.name = "A";
    profile.model = "m-a";
    profile.quality = 1;
    Nau::AiProfiles::writeProfile(settings, profile);
    Nau::AiProfiles::setActiveProfileId(settings, "id-1");

    // Upsert the same id with a new model.
    profile.model = "m-a-2";
    Nau::AiProfiles::writeProfile(settings, profile);

    const QVector<AiProfile> profiles = Nau::AiProfiles::loadProfiles(settings);
    ASSERT_EQ(profiles.size(), 1);
    EXPECT_EQ(profiles[0].model, QStringLiteral("m-a-2"));
    EXPECT_EQ(Nau::AiProfiles::activeProfileId(settings), QStringLiteral("id-1"));

    QFile::remove(path);
}


// ** ToolRegistry tests

TEST(ToolRegistryTests, registerAndDispatch)
{
    ToolRegistry registry;
    ToolDefinition definition;
    definition.name = "echo";
    definition.parametersJsonSchema = "{}";
    definition.requiresConfirm = false;
    registry.registerTool(definition, [](const std::string& arguments) {
        ToolResult result;
        result.content = "echo:" + arguments;
        return result;
    });

    EXPECT_TRUE(registry.hasTool("echo"));
    EXPECT_FALSE(registry.requiresConfirm("echo"));

    ToolCall call;
    call.id = "call_1";
    call.name = "echo";
    call.argumentsJson = "{}";

    const ToolResult result = registry.execute(call);
    EXPECT_EQ(result.content, "echo:{}");
    EXPECT_EQ(result.toolCallId, "call_1");
    EXPECT_FALSE(result.isError);
}

TEST(ToolRegistryTests, unknownToolReturnsError)
{
    ToolRegistry registry;
    ToolCall call;
    call.id = "call_1";
    call.name = "nope";

    const ToolResult result = registry.execute(call);
    EXPECT_TRUE(result.isError);
}

TEST(ToolRegistryTests, confirmFlagIsRespected)
{
    ToolRegistry registry;
    ToolDefinition definition;
    definition.name = "write";
    definition.requiresConfirm = true;
    definition.parametersJsonSchema = "{}";
    registry.registerTool(definition, [](const std::string&) {
        return ToolResult{};
    });

    EXPECT_TRUE(registry.requiresConfirm("write"));
}


// ** ContextManager tool-sequence sanitizer tests

TEST(ContextManagerTests, sanitizeInsertsMissingToolResults)
{
    AgentHistory history;

    AgentMessage system;
    system.role = AgentMessage::Role::System;
    system.content = "SYSTEM";
    history.push_back(system);

    AgentMessage assistant;
    assistant.role = AgentMessage::Role::Assistant;
    assistant.toolCallsJson = {
        R"json({"function":{"name":"tool_a"},"id":"call_1","type":"function"})json",
        R"json({"function":{"name":"tool_b"},"id":"call_2","type":"function"})json",
    };
    history.push_back(assistant);

    // Only the first call was answered; the turn was interrupted before call_2.
    AgentMessage toolResult;
    toolResult.role = AgentMessage::Role::Tool;
    toolResult.toolCallId = "call_1";
    toolResult.toolName = "tool_a";
    toolResult.content = "ok";
    history.push_back(toolResult);

    const size_t fixed = ContextManager::sanitizeToolSequences(history);

    EXPECT_EQ(fixed, 1u);
    ASSERT_EQ(history.size(), 4u);
    EXPECT_EQ(history[3].role, AgentMessage::Role::Tool);
    EXPECT_EQ(history[3].toolCallId, "call_2");
    EXPECT_EQ(history[3].toolName, "tool_b");
}

TEST(ContextManagerTests, sanitizeDropsOrphanToolMessage)
{
    AgentHistory history;

    AgentMessage system;
    system.role = AgentMessage::Role::System;
    system.content = "SYSTEM";
    history.push_back(system);

    AgentMessage user;
    user.role = AgentMessage::Role::User;
    user.content = "hello";
    history.push_back(user);

    // Tool result with no requesting assistant message (dropped by compaction).
    AgentMessage orphan;
    orphan.role = AgentMessage::Role::Tool;
    orphan.toolCallId = "call_gone";
    orphan.content = "stale";
    history.push_back(orphan);

    const size_t fixed = ContextManager::sanitizeToolSequences(history);

    EXPECT_EQ(fixed, 1u);
    ASSERT_EQ(history.size(), 2u);
    EXPECT_EQ(history.back().role, AgentMessage::Role::User);
}

TEST(ContextManagerTests, applyKeepsToolProtocolValidAfterCompaction)
{
    // Long conversation with a tool group in the middle; the token budget forces
    // compaction that would cut the group.
    AgentHistory history;

    AgentMessage system;
    system.role = AgentMessage::Role::System;
    system.content = "SYSTEM";
    history.push_back(system);

    for (int i = 0; i < 30; ++i) {
        AgentMessage user;
        user.role = AgentMessage::Role::User;
        user.content = std::string(400, 'u');
        history.push_back(user);

        AgentMessage assistant;
        assistant.role = AgentMessage::Role::Assistant;
        assistant.toolCallsJson = {R"json({"function":{"name":"tool_x"},"id":"call_x","type":"function"})json"};
        assistant.content = std::string(400, 'a');
        history.push_back(assistant);

        AgentMessage toolResult;
        toolResult.role = AgentMessage::Role::Tool;
        toolResult.toolCallId = "call_x";
        toolResult.toolName = "tool_x";
        toolResult.content = std::string(400, 't');
        history.push_back(toolResult);
    }

    ContextManager context(2000);
    context.apply(history);

    // Invariant: every assistant with tool calls is immediately followed by a
    // tool result per call id, and no orphan tool messages exist.
    for (size_t i = 0; i < history.size(); ++i) {
        const AgentMessage& message = history[i];
        if (message.role == AgentMessage::Role::Assistant && !message.toolCallsJson.empty()) {
            ASSERT_LT(i + 1, history.size());
            EXPECT_EQ(history[i + 1].role, AgentMessage::Role::Tool);
            EXPECT_EQ(history[i + 1].toolCallId, "call_x");
        }
        if (message.role == AgentMessage::Role::Tool) {
            ASSERT_GT(i, 0u);
            const auto& prev = history[i - 1];
            EXPECT_TRUE(prev.role == AgentMessage::Role::Assistant || prev.role == AgentMessage::Role::Tool);
        }
    }
}
