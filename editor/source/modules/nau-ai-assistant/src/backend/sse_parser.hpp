// sse_parser.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Minimal Server-Sent Events parser. It reassembles data fields out of a raw
// byte stream that may be split anywhere (including inside an event or a line)
// and emits complete event payloads. Pure logic, no Qt / network dependencies.

#pragma once

#include <string>
#include <vector>


// ** SseParser

class SseParser
{
public:
    // Feeds a raw chunk received from the transport. Returns the data payloads
    // of all events completed by this chunk. The returned strings do not include
    // the "data:" prefixes nor the trailing newlines.
    std::vector<std::string> feed(const std::string& chunk);

    // Flushes a possibly incomplete trailing event (no terminating blank line).
    std::vector<std::string> finish();

private:
    void handleLine(const std::string& line);
    void dispatchEvent();

private:
    std::string m_lineBuffer;
    std::string m_dataField;
    bool m_hasData = false;
};
