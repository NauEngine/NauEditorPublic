// read_engine_api_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Searches the engine public headers for a class/function name and returns the
// matching declarations. Reduces context consumption vs reading whole files.

#include "nau_ai_tools.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStringList>

#include <filesystem>
#include <sstream>
#include <string>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "query": {"type": "string", "description": "Class or function name to search for"}
        },
        "required": ["query"]
    })json";


    std::string readHeaderMatches(const QString& rootDir, const std::string& query, int maxMatches)
    {
        std::ostringstream out;
        int count = 0;

        const QStringList filters = {QStringLiteral("*.h"), QStringLiteral("*.hpp")};
        const QDir dir(rootDir);
        QDirIterator it(rootDir, filters, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString filePath = it.next();
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                continue;
            }
            const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
            file.close();

            const QString displayPath = dir.relativeFilePath(filePath);
            for (const QString& line : lines) {
                if (line.contains(QString::fromStdString(query), Qt::CaseInsensitive)) {
                    out << displayPath.toStdString() << ": " << line.trimmed().toStdString() << "\n";
                    if (++count >= maxMatches) {
                        return out.str();
                    }
                }
            }
        }
        return out.str();
    }
}  // namespace


namespace Nau::AiTools
{
    void registerReadEngineApiTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "read_engine_api";
        definition.description = "Searches the engine public headers for a class/function name and returns "
                                 "matching declarations. Read-only.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                result.isError = true;
                result.content = "Invalid arguments JSON.";
                return result;
            }

            const std::string query = doc.object().value("query").toString().toStdString();
            if (query.empty()) {
                result.isError = true;
                result.content = "Query is required.";
                return result;
            }

            const QString sdkInclude = QCoreApplication::applicationDirPath() + "/NauEngineSDK/include";
            const QString editorInclude = QCoreApplication::applicationDirPath() + "/../source/editor-core/include";

            std::ostringstream out;
            out << "Matches for '" << query << "':\n";

            if (QDir(sdkInclude).exists()) {
                out << readHeaderMatches(sdkInclude, query, 40);
            }
            if (QDir(editorInclude).exists()) {
                out << readHeaderMatches(editorInclude, query, 20);
            }

            if (out.str().find(':') == std::string::npos) {
                result.content = "No matches found for '" + query + "'.";
                result.summary = "no matches for '" + query + "'";
                return result;
            }

            result.content = out.str();
            result.summary = "api search: " + query;
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
