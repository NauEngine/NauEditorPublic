// file_read_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"
#include "file_tools_common.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QTextStream>

#include <sstream>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "path": {"type": "string", "description": "Project-relative path to the file to read"},
            "startLine": {"type": "integer", "description": "Optional 1-based first line to read"},
            "endLine": {"type": "integer", "description": "Optional 1-based last line to read (inclusive)"}
        },
        "required": ["path"]
    })json";
}  // namespace


namespace Nau::AiTools
{
    void registerReadProjectFileTool(ToolRegistry& registry, const std::string& projectRoot)
    {
        ToolDefinition definition;
        definition.name = "read_project_file";
        definition.description = "Reads a text file from the project by its project-relative path. "
                                 "Optionally reads only a range of lines.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;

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
            const int startLine = args.value("startLine").toInt(-1);
            const int endLine = args.value("endLine").toInt(-1);

            const std::string resolved = resolveProjectPath(projectRoot, path);
            if (resolved.empty()) {
                result.isError = true;
                result.content = "Invalid or unsafe file path: " + path;
                return result;
            }

            QFile file(QString::fromStdString(resolved));
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                result.isError = true;
                result.content = "Failed to open file: " + path;
                return result;
            }

            QStringList lines;
            QTextStream stream(&file);
            while (!stream.atEnd()) {
                lines.append(stream.readLine());
            }

            if (startLine > 0 || endLine > 0) {
                const int first = startLine > 0 ? startLine : 1;
                const int last = endLine > 0 ? endLine : lines.size();
                if (first > lines.size() || first > last) {
                    result.isError = true;
                    result.content = "Requested line range is out of bounds.";
                    return result;
                }

                QStringList range;
                for (int i = first; i <= last && i <= lines.size(); ++i) {
                    range.append(lines.at(i - 1));
                }
                result.content = range.join("\n").toStdString();
            } else {
                result.content = lines.join("\n").toStdString();
            }

            std::ostringstream header;
            header << "File '" << path << "' read (" << lines.size() << " lines).\n\n";
            result.content = header.str() + result.content;
            result.summary = "read '" + path + "' (" + std::to_string(lines.size()) + " lines)";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
