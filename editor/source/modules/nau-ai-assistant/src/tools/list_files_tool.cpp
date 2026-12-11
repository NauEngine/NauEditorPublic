// list_files_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Read-only tool that lists the project file tree, so the agent can discover
// the project structure without guessing exact paths.

#include "nau_ai_tools.hpp"
#include "file_tools_common.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "path": {"type": "string", "description": "Project-relative directory to list (default: project root)"},
            "depth": {"type": "integer", "description": "Recursion depth (1..6, default 2)"},
            "mask": {"type": "string", "description": "Optional filename glob-like suffix filter, e.g. '.cpp' or 'CMake'"},
            "maxEntries": {"type": "integer", "description": "Maximum number of entries to return (default 500)"},
            "includeBuildArtifacts": {"type": "boolean", "description": "Include bin/build/.editor/.git artifacts (default false)"}
        }
    })json";


    bool isExcludedDir(const std::string& name)
    {
        return name == "bin" || name == "build" || name == ".editor" || name == ".git"
            || name == ".vs" || name == ".idea" || name == "node_modules";
    }


    bool matchesMask(const std::string& name, const std::string& mask)
    {
        if (mask.empty() || mask == "*") {
            return true;
        }
        // Simple case-insensitive substring match - good enough for discovery.
        std::string lowerName = name;
        std::string lowerMask = mask;
        std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(lowerMask.begin(), lowerMask.end(), lowerMask.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return lowerName.find(lowerMask) != std::string::npos;
    }


    void listRecursive(const std::filesystem::path& dir, int depth, int maxDepth,
                       const std::string& mask, size_t maxEntries, bool includeBuildArtifacts,
                       const std::string& indent, std::ostringstream& out, size_t& count)
    {
        if (depth > maxDepth || count >= maxEntries) {
            return;
        }

        std::error_code ec;
        std::vector<std::filesystem::directory_entry> entries;
        for (const auto& entry : std::filesystem::directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            entries.push_back(entry);
        }

        // Directories first, then files, alphabetical.
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
            const bool aDir = a.is_directory();
            const bool bDir = b.is_directory();
            if (aDir != bDir) {
                return aDir;
            }
            return a.path().filename().string() < b.path().filename().string();
        });

        for (const auto& entry : entries) {
            if (count >= maxEntries) {
                out << indent << "... (truncated)\n";
                return;
            }

            const std::string name = entry.path().filename().string();
            const bool isDir = entry.is_directory();

            if (isDir) {
                if (!includeBuildArtifacts && isExcludedDir(name)) {
                    continue;
                }
                out << indent << name << "/\n";
                ++count;
                listRecursive(entry.path(), depth + 1, maxDepth, mask, maxEntries, includeBuildArtifacts, indent + "  ", out, count);
            } else if (matchesMask(name, mask)) {
                out << indent << name << "\n";
                ++count;
            }
        }
    }
}  // namespace


namespace Nau::AiTools
{
    void registerListFilesTool(ToolRegistry& registry, const std::string& projectRoot)
    {
        ToolDefinition definition;
        definition.name = "list_project_files";
        definition.description = "Lists the project file tree under a project-relative directory. "
                                 "Use it to discover the project structure before reading specific files. "
                                 "Read-only.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [projectRoot](const std::string& argumentsJson) {
            ToolResult result;

            std::string path;
            int depth = 2;
            std::string mask;
            int maxEntries = 500;
            bool includeBuildArtifacts = false;

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                const QJsonObject args = doc.object();
                path = args.value("path").toString().toStdString();
                depth = args.value("depth").toInt(2);
                mask = args.value("mask").toString().toStdString();
                maxEntries = args.value("maxEntries").toInt(500);
                includeBuildArtifacts = args.value("includeBuildArtifacts").toBool(false);
            }

            depth = std::clamp(depth, 1, 6);
            maxEntries = std::clamp(maxEntries, 10, 5000);

            std::string resolved = projectRoot;
            if (!path.empty()) {
                resolved = resolveProjectPath(projectRoot, path);
                if (resolved.empty()) {
                    result.isError = true;
                    result.content = "Invalid or unsafe directory path: " + path;
                    return result;
                }
            }

            std::error_code ec;
            if (!std::filesystem::exists(resolved, ec) || !std::filesystem::is_directory(resolved, ec)) {
                result.isError = true;
                result.content = "Directory not found: " + (path.empty() ? std::string(".") : path);
                return result;
            }

            std::ostringstream out;
            out << "Listing of '" << (path.empty() ? std::string(".") : path) << "' (depth " << depth << "):\n";
            size_t count = 0;
            listRecursive(resolved, 0, depth, mask, static_cast<size_t>(maxEntries), includeBuildArtifacts, "", out, count);

            result.content = out.str();
            result.summary = "listing '" + (path.empty() ? std::string(".") : path) + "', " + std::to_string(count) + " entries";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
