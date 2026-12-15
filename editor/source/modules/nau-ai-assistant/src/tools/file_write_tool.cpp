// file_write_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"
#include "file_tools_common.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "path": {"type": "string", "description": "Project-relative path to the file to write"},
            "content": {"type": "string", "description": "Full new content of the file"}
        },
        "required": ["path", "content"]
    })json";
}  // namespace


namespace Nau::AiTools
{
    void registerWriteProjectFileTool(ToolRegistry& registry, const std::string& projectRoot)
    {
        ToolDefinition definition;
        definition.name = "write_project_file";
        definition.description = "Writes the full content of a project file (creates the file and "
                                 "its parent directories if needed). This is a destructive action "
                                 "and always requires user confirmation.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [projectRoot](const std::string& argumentsJson) {
            ToolResult result;

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                result.isError = true;
                result.content = "Invalid arguments JSON.";
                return result;
            }

            const QJsonObject args = doc.object();
            const std::string path = args.value("path").toString().toStdString();
            const std::string content = args.value("content").toString().toStdString();

            if (path.empty()) {
                result.isError = true;
                result.content = "File path is required.";
                return result;
            }
            // Guard against silently truncating a file with empty content.
            if (!args.contains("content") || content.empty()) {
                result.isError = true;
                result.content = "Content is required to write the file (refusing to truncate it to empty).";
                return result;
            }

            const std::string resolved = resolveProjectPath(projectRoot, path);
            if (resolved.empty()) {
                result.isError = true;
                result.content = "Invalid or unsafe file path: " + path;
                return result;
            }

            const QFileInfo fileInfo(QString::fromStdString(resolved));
            if (!fileInfo.dir().exists()) {
                QDir().mkpath(fileInfo.dir().absolutePath());
            }

            QFile file(QString::fromStdString(resolved));
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
                result.isError = true;
                result.content = "Failed to write file: " + path;
                return result;
            }

            file.write(content.data(), static_cast<qint64>(content.size()));
            file.close();

            result.content = "File '" + path + "' written successfully (" + std::to_string(content.size()) + " bytes).";
            result.summary = "wrote '" + path + "' (" + std::to_string(content.size()) + " bytes)";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
