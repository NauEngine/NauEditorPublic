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

    const fs::path root = fs::absolute(fs::path(projectRoot));
    fs::path candidate(relativePath);

    if (candidate.is_absolute()) {
        return {};
    }

    const fs::path combined = (root / candidate).lexically_normal();
    const fs::path relative = combined.lexically_relative(root);
    if (relative.empty() || relative.string().rfind("..", 0) == 0) {
        return {};
    }

    return combined.string();
}
