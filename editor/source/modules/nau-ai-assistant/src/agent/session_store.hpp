// session_store.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// JSON persistence of the conversation history, so the dialog survives an
// editor restart.

#pragma once

#include "backend/i_agent_backend.hpp"

#include <string>


// ** SessionStore

class SessionStore
{
public:
    // Writes the history to the given file path (creates parent directories).
    static bool saveHistory(const std::string& filePath, const AgentHistory& history);

    // Reads the history from the given file path. Returns an empty history if
    // the file does not exist or cannot be parsed.
    static AgentHistory loadHistory(const std::string& filePath);
};
