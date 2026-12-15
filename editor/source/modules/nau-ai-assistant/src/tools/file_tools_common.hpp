// file_tools_common.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Shared helpers for file-based tools.

#pragma once

#include <filesystem>
#include <string>


// ** ResolveProjectPath
//
// Resolves a project-relative path inside the project root. Returns an empty
// string if the path is absolute or tries to escape the root.

inline std::string resolveProjectPath(const std::string& projectRoot, const std::string& relativePath)
{
    namespace fs = std::filesystem;

    if (relativePath.empty()) {
        return {};
    }

    // u8path/u8string interpret the std::string as UTF-8, so non-ASCII (e.g.
    // Cyrillic) project paths survive the round-trip on Windows.
    const fs::path root = fs::absolute(fs::u8path(projectRoot));
    fs::path candidate = fs::u8path(relativePath);

    if (candidate.is_absolute()) {
        return {};
    }

    const fs::path combined = (root / candidate).lexically_normal();
    const fs::path relative = combined.lexically_relative(root);
    if (relative.empty() || relative.string().rfind("..", 0) == 0) {
        return {};
    }

    const std::u8string u8 = combined.u8string();
    return std::string(u8.begin(), u8.end());
}
