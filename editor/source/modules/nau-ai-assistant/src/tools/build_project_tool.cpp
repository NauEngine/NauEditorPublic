// build_project_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"
#include "nau/project_build/nau_build_controller.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <string>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "config": {"type": "string", "description": "Build configuration (Debug or Release)", "enum": ["Debug", "Release"]}
        }
    })json";
}  // namespace


namespace Nau::AiTools
{
    void registerBuildProjectTool(ToolRegistry& registry, NauBuildController* controller)
    {
        ToolDefinition definition;
        definition.name = "build_project";
        definition.description = "Builds the project. This is a heavy operation that may stop a running "
                                 "game, so it always requires user confirmation. The build runs "
                                 "asynchronously and its progress is reported in the chat.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [controller](const std::string& argumentsJson) {
            ToolResult result;

            if (controller == nullptr) {
                result.isError = true;
                result.content = "Build controller is not available.";
                return result;
            }

            QString config = QStringLiteral("Debug");
            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                const QString configArg = doc.object().value("config").toString();
                if (!configArg.isEmpty()) {
                    config = configArg;
                }
            }

            if (controller->isBuilding()) {
                result.isError = true;
                result.content = "A build is already in progress.";
                return result;
            }

            controller->startBuild(config);

            result.summary = "build started (" + config.toStdString() + ")";
            result.content = "Build started with configuration '" + config.toStdString() + "'. Progress will appear in the chat.";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
