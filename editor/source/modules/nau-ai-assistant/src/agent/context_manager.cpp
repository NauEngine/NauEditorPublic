// context_manager.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "context_manager.hpp"

#include <algorithm>
#include <sstream>


namespace
{
    // Extracts a JSON string field from a compact serialized object without
    // pulling a JSON dependency into this Qt-free translation unit.
    std::string extractJsonField(const std::string& json, const char* field)
    {
        const std::string needle = std::string("\"") + field + "\":\"";
        const size_t start = json.find(needle);
        if (start == std::string::npos) {
            return {};
        }
        const size_t valueStart = start + needle.size();
        const size_t valueEnd = json.find('"', valueStart);
        if (valueEnd == std::string::npos) {
            return {};
        }
        return json.substr(valueStart, valueEnd - valueStart);
    }

    // Ids of the tool calls requested by an assistant message.
    std::vector<std::string> requestedToolCallIds(const AgentMessage& message)
    {
        std::vector<std::string> ids;
        for (const auto& callJson : message.toolCallsJson) {
            const std::string id = extractJsonField(callJson, "id");
            if (!id.empty()) {
                ids.push_back(id);
            }
        }
        return ids;
    }

    std::string toolNameFromCallJson(const std::string& callJson)
    {
        return extractJsonField(callJson, "name");
    }
}  // namespace


namespace
{
    // Builds a compact, single-line-per-message digest of the messages that are
    // about to be dropped, so the resulting summary actually shrinks the history
    // instead of preserving the whole dropped text verbatim.
    std::string buildHeaderSummary(const AgentHistory& history, size_t firstKeptIndex)
    {
        constexpr size_t maxChars = 80;

        std::ostringstream out;
        out << firstKeptIndex << " earlier messages summarized:\n";
        for (size_t i = 0; i < firstKeptIndex; ++i) {
            const auto& message = history[i];
            std::string content = message.content;
            std::replace(content.begin(), content.end(), '\n', ' ');
            if (content.size() > maxChars) {
                content = content.substr(0, maxChars) + "...";
            }

            switch (message.role) {
                case AgentMessage::Role::System:
                    out << "- system: ";
                    break;
                case AgentMessage::Role::User:
                    out << "- user: ";
                    break;
                case AgentMessage::Role::Assistant:
                    out << "- assistant: ";
                    break;
                case AgentMessage::Role::Tool:
                    out << "- tool " << message.toolName << ": ";
                    break;
            }
            out << content << "\n";
        }
        return out.str();
    }
}  // namespace


// ** ContextManager

ContextManager::ContextManager(size_t tokenLimit)
    : m_tokenLimit(tokenLimit)
{
}

void ContextManager::setTokenLimit(size_t tokenLimit)
{
    m_tokenLimit = tokenLimit;
}

size_t ContextManager::tokenLimit() const
{
    return m_tokenLimit;
}

void ContextManager::setSummarizer(Summarizer summarizer)
{
    m_summarizer = std::move(summarizer);
}

size_t ContextManager::estimateTokens(const std::string& text)
{
    return (text.size() / 4) + 1;
}

size_t ContextManager::estimateTokens(const AgentHistory& history) const
{
    size_t total = 0;
    for (const auto& message : history) {
        total += estimateTokens(message.content);
    }
    return total;
}

bool ContextManager::apply(AgentHistory& history)
{
    bool modified = false;

    // Step 0: repair the tool-call protocol. Runs unconditionally so sessions
    // already poisoned (interrupted turn, older compaction) self-heal on the
    // next request even when the budget is not exceeded.
    if (sanitizeToolSequences(history) > 0) {
        modified = true;
    }

    if (estimateTokens(history) <= m_tokenLimit) {
        return modified;
    }

    // Step 1: over budget - trim the fattest tool results first. The per-message
    // cap scales with the budget instead of a fixed 2k characters, so normal-sized
    // results (e.g. a single 8k-char file) are not spuriously truncated.
    const size_t maxChars = std::max<size_t>(4096, (m_tokenLimit * 4) / 10);
    if (trimToolResults(history, maxChars) > 0) {
        modified = true;
    }

    if (estimateTokens(history) <= m_tokenLimit) {
        return modified;
    }

    // Step 2: compaction. Everything before the kept tail is replaced with a summary.
    const size_t keepRecent = std::min<size_t>(KeepRecentMessages, history.size());
    size_t firstKeptIndex = 0;
    if (history.size() > keepRecent) {
        firstKeptIndex = history.size() - keepRecent;
        // Never drop the leading system prompt.
        if (!history.empty() && history.front().role == AgentMessage::Role::System) {
            firstKeptIndex = std::max<size_t>(firstKeptIndex, 1);
        }
    }

    if (firstKeptIndex == 0) {
        return modified;
    }

    std::string summary;
    if (m_summarizer) {
        std::ostringstream droppedText;
        for (size_t i = 0; i < firstKeptIndex; ++i) {
            const auto& message = history[i];
            if (message.role == AgentMessage::Role::Tool) {
                droppedText << "[tool " << message.toolName << "]\n" << message.content << "\n";
            } else {
                droppedText << message.content << "\n";
            }
        }
        summary = m_summarizer(droppedText.str());
    } else {
        // Honest fallback: short per-message headers, so the history actually shrinks.
        summary = buildHeaderSummary(history, firstKeptIndex);
    }

    modified = true;
    compact(history, summary, keepRecent);

    // Compaction may cut a tool group in half: repair the protocol so the next
    // request is not rejected with HTTP 400 (assistant with tool_calls must be
    // followed by matching tool results).
    sanitizeToolSequences(history);
    return modified;
}

size_t ContextManager::sanitizeToolSequences(AgentHistory& history)
{
    size_t fixed = 0;

    // Pass 1: every requested tool call must be answered by a tool message
    // right after its assistant message; insert placeholders for missing ones.
    for (size_t i = 0; i < history.size(); ++i) {
        const AgentMessage& message = history[i];
        if (message.role != AgentMessage::Role::Assistant || message.toolCallsJson.empty()) {
            continue;
        }

        const auto ids = requestedToolCallIds(message);
        // Copy the call JSONs up front: history.insert() below can reallocate and
        // invalidate the `message` reference (use-after-free on toolCallsJson[k]).
        const auto toolCallsJson = message.toolCallsJson;
        size_t j = i + 1;
        for (size_t k = 0; k < ids.size(); ++k) {
            const bool answered = j < history.size()
                && history[j].role == AgentMessage::Role::Tool
                && history[j].toolCallId == ids[k];
            if (!answered) {
                AgentMessage placeholder;
                placeholder.role = AgentMessage::Role::Tool;
                placeholder.toolCallId = ids[k];
                placeholder.toolName = toolNameFromCallJson(toolCallsJson[k]);
                placeholder.content = "[tool result unavailable: the turn was interrupted]";
                placeholder.summary = "Interrupted";
                history.insert(history.begin() + j, std::move(placeholder));
                ++fixed;
            }
            ++j;
        }
        i = j - 1;  // Skip the tool group we just completed.
    }

    // Pass 2: drop tool messages that no preceding assistant message requested
    // (orphans left by compaction cutting a tool group, or foreign ids).
    for (size_t i = 0; i < history.size(); ++i) {
        if (history[i].role != AgentMessage::Role::Tool) {
            continue;
        }

        // The requesting assistant is the nearest non-tool message before the group.
        size_t groupStart = i;
        while (groupStart > 0 && history[groupStart - 1].role == AgentMessage::Role::Tool) {
            --groupStart;
        }

        bool requested = false;
        if (groupStart > 0 && history[groupStart - 1].role == AgentMessage::Role::Assistant) {
            const auto ids = requestedToolCallIds(history[groupStart - 1]);
            requested = std::find(ids.begin(), ids.end(), history[i].toolCallId) != ids.end();
        }

        if (!requested) {
            history.erase(history.begin() + i);
            --i;
            ++fixed;
        }
    }

    return fixed;
}

size_t ContextManager::trimToolResults(AgentHistory& history, size_t maxChars)
{
    size_t trimmedCount = 0;
    for (auto& message : history) {
        if (message.role != AgentMessage::Role::Tool) {
            continue;
        }
        // Idempotency: never re-trim an already-trimmed message, otherwise the
        // "[tool result truncated]" headers accumulate on every turn.
        if (message.toolResultTrimmed) {
            continue;
        }
        if (message.content.size() <= maxChars) {
            continue;
        }
        message.content = makeHeader(message.content, maxChars);
        message.toolResultTrimmed = true;
        ++trimmedCount;
    }
    return trimmedCount;
}

size_t ContextManager::compact(AgentHistory& history, const std::string& summary, size_t keepRecent)
{
    if (history.empty()) {
        return 0;
    }

    keepRecent = std::min<size_t>(keepRecent, history.size());
    size_t firstKeptIndex = history.size() - keepRecent;
    if (history.front().role == AgentMessage::Role::System) {
        firstKeptIndex = std::max<size_t>(firstKeptIndex, 1);
    }

    if (firstKeptIndex == 0) {
        return 0;
    }

    AgentMessage summaryMessage;
    summaryMessage.role = AgentMessage::Role::System;
    summaryMessage.content = "[Conversation compacted]\n" + summary;

    AgentHistory compacted;
    compacted.reserve(history.size() - firstKeptIndex + 2);

    // Always keep the original system prompt verbatim.
    if (history.front().role == AgentMessage::Role::System) {
        compacted.push_back(history.front());
    }

    compacted.push_back(std::move(summaryMessage));
    for (size_t i = firstKeptIndex; i < history.size(); ++i) {
        compacted.push_back(std::move(history[i]));
    }

    const size_t removed = firstKeptIndex;
    history = std::move(compacted);
    return removed;
}

std::string ContextManager::makeHeader(const std::string& content, size_t maxChars)
{
    if (content.size() <= maxChars) {
        return content;
    }

    size_t newlineCount = 0;
    for (char ch : content) {
        if (ch == '\n') {
            ++newlineCount;
        }
    }

    std::ostringstream header;
    header << "[tool result truncated] " << content.size() << " characters, "
           << newlineCount << " lines. First " << maxChars << " characters:\n";
    header << content.substr(0, maxChars);
    header << "\n...[truncated]";
    return header.str();
}
