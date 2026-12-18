// build_log_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau_log.hpp"
#include "nau/nau_editor_engine_log.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <algorithm>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "lines": {"type": "integer", "description": "Number of recent log lines to return (default 100)"}
        }
    })json";


    // ** NauBuildLogBuffer
    //
    // Ring buffer of the most recent build logger messages.

    class NauBuildLogBuffer : public QObject
    {
    public:
        NauBuildLogBuffer()
        {
            connect(&NauLog::buildLogger(), &NauEngineLogger::eventMessageReceived, this,
                [this](int64_t, NauEngineLogLevel, const std::string& loggerName, const std::string& message) {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_lines.push_back(loggerName + ": " + message);
                    if (m_lines.size() > MaxLines) {
                        m_lines.pop_front();
                    }
                });
        }

        std::vector<std::string> lastLines(int count) const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            std::vector<std::string> result;
            const int start = std::max(0, static_cast<int>(m_lines.size()) - count);
            for (int i = start; i < static_cast<int>(m_lines.size()); ++i) {
                result.push_back(m_lines[i]);
            }
            return result;
        }

    private:
        static constexpr size_t MaxLines = 1000;
        mutable std::mutex m_mutex;
        std::deque<std::string> m_lines;
    };


    NauBuildLogBuffer& buildLogBuffer()
    {
        static NauBuildLogBuffer buffer;
        return buffer;
    }
}  // namespace


namespace Nau::AiTools
{
    void initializeBuildLogBuffer()
    {
        // Force creation of the ring buffer (and its subscription to the build
        // logger) as early as possible.
        buildLogBuffer();
    }

    void registerBuildLogTool(ToolRegistry& registry)
    {
        // Subscribe to the build logger immediately, so messages produced before
        // the first get_build_log call are not lost.
        buildLogBuffer();

        ToolDefinition definition;
        definition.name = "get_build_log";
        definition.description = "Returns the most recent lines from the build logger.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            int lines = 100;
            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                lines = doc.object().value("lines").toInt(100);
            }
            lines = std::clamp(lines, 1, 1000);

            const std::vector<std::string> recent = buildLogBuffer().lastLines(lines);
            if (recent.empty()) {
                result.content = "Build log is empty.";
                return result;
            }

            std::ostringstream out;
            out << "Last " << recent.size() << " build log line(s):\n";
            for (const auto& line : recent) {
                out << line << "\n";
            }
            result.content = out.str();
            result.summary = std::to_string(recent.size()) + " build log lines";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
