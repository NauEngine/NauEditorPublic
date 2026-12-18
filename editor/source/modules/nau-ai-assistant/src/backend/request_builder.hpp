// request_builder.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Small, unit-testable helpers for building backend requests.

#pragma once

#include "backend/i_agent_backend.hpp"

#include <string>


// Builds the Authorization header value. Returns an empty string when the API
// key is empty, so local endpoints (e.g. Ollama) do not get the header at all.
inline std::string buildAuthorizationHeader(const AgentBackendConfig& config)
{
    if (config.apiKey.empty()) {
        return {};
    }
    return std::string("Authorization: Bearer ") + config.apiKey;
}
