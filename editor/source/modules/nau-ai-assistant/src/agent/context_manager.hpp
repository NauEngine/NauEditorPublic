// context_manager.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Keeps the conversation history within a configurable token budget for
// long-running sessions. Pure logic, no Qt / network dependencies.

#pragma once

#include "backend/i_agent_backend.hpp"

#include <cstddef>
#include <functional>
#include <string>


// ** ContextManager
//
// Estimates token usage with a rough characters/4 heuristic which is enough
// for the MVP. When the budget is exceeded it first trims bulky tool results
// down to a short header, then (if still over budget) replaces the oldest
// messages with a single summary block while always keeping the system prompt
// and the most recent messages verbatim.

class ContextManager
{
public:
    static constexpr size_t DefaultTokenLimit = 128000;
    static constexpr size_t KeepRecentMessages = 10;

    // Optional model-backed summarizer. Receives the text of the messages that
    // are about to be dropped and returns a summary. If it is not set, a
    // deterministic fallback summary is produced.
    using Summarizer = std::function<std::string(const std::string&)>;

    explicit ContextManager(size_t tokenLimit = DefaultTokenLimit);

    void setTokenLimit(size_t tokenLimit);
    size_t tokenLimit() const;

    void setSummarizer(Summarizer summarizer);

    static size_t estimateTokens(const std::string& text);
    size_t estimateTokens(const AgentHistory& history) const;

    // Applies the budget strategy in place. Returns true if the history was modified.
    bool apply(AgentHistory& history);

    // Truncates the content of tool-result messages longer than maxChars to a
    // short header. Returns the number of messages that were truncated.
    static size_t trimToolResults(AgentHistory& history, size_t maxChars = 2000);

    // Replaces the oldest messages with a summary block, keeping the system
    // prompt and the last keepRecent messages verbatim. Returns the removed count.
    static size_t compact(AgentHistory& history, const std::string& summary, size_t keepRecent = KeepRecentMessages);

    // Repairs the tool-call protocol: an assistant message with tool calls must be
    // followed by a tool result per requested id. Inserts placeholder results for
    // missing answers (interrupted turn, compaction split) and drops orphan tool
    // messages. Returns the number of fixed messages. Must run after compaction,
    // which may cut a tool group in half.
    static size_t sanitizeToolSequences(AgentHistory& history);

private:
    static std::string makeHeader(const std::string& content, size_t maxChars);

private:
    size_t m_tokenLimit;
    Summarizer m_summarizer;
};
