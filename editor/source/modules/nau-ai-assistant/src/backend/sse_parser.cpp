// sse_parser.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "sse_parser.hpp"


// ** SseParser

std::vector<std::string> SseParser::feed(const std::string& chunk)
{
    std::vector<std::string> events;

    m_lineBuffer += chunk;
    size_t lineStart = 0;
    while (true) {
        const size_t newlinePos = m_lineBuffer.find('\n', lineStart);
        if (newlinePos == std::string::npos) {
            break;
        }

        std::string line = m_lineBuffer.substr(lineStart, newlinePos - lineStart);
        lineStart = newlinePos + 1;

        // Normalize CRLF.
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        handleLine(line);
        if (line.empty()) {
            if (m_hasData) {
                events.push_back(m_dataField);
            }
            m_dataField.clear();
            m_hasData = false;
        }
    }

    m_lineBuffer.erase(0, lineStart);
    return events;
}

std::vector<std::string> SseParser::finish()
{
    std::vector<std::string> events;

    // Process whatever remains as a final line without requiring a blank terminator.
    if (!m_lineBuffer.empty()) {
        std::string line = m_lineBuffer;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        handleLine(line);
        m_lineBuffer.clear();
    }

    if (m_hasData) {
        events.push_back(m_dataField);
    }
    m_dataField.clear();
    m_hasData = false;
    return events;
}

void SseParser::handleLine(const std::string& line)
{
    // Comments.
    if (!line.empty() && line.front() == ':') {
        return;
    }

    constexpr const char* dataPrefix = "data:";
    if (line.rfind(dataPrefix, 0) == 0) {
        std::string value = line.substr(std::string(dataPrefix).size());
        // A single optional leading space after the colon is stripped.
        if (!value.empty() && value.front() == ' ') {
            value.erase(0, 1);
        }

        if (m_hasData) {
            m_dataField += '\n';
        }
        m_dataField += value;
        m_hasData = true;
    }
}
