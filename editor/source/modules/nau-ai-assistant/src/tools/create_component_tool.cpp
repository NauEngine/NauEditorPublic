// create_component_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Scaffolds a new game component (header + source) following the project's
// component template, and registers it in the game module.

#include "nau_ai_tools.hpp"
#include "file_tools_common.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QTextStream>

#include <string>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "name": {"type": "string", "description": "Component class name, e.g. MySpinner"},
            "directory": {"type": "string", "description": "Project-relative directory for the files (default source/game/main_module)"}
        },
        "required": ["name"]
    })json";


    std::string lowerFirst(const std::string& value)
    {
        if (value.empty()) {
            return value;
        }
        std::string result = value;
        result[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(result[0])));
        return result;
    }


    bool writeFile(const QString& path, const QString& content, std::string& error)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            error = "Failed to write " + path.toStdString();
            return false;
        }
        file.write(content.toUtf8());
        file.close();
        return true;
    }
}  // namespace


namespace Nau::AiTools
{
    void registerCreateComponentTool(ToolRegistry& registry, const std::string& projectRoot)
    {
        ToolDefinition definition;
        definition.name = "create_component";
        definition.description = "Scaffolds a new game component (.h/.cpp) from the project template and "
                                 "registers it in the game module. Destructive-ish (creates files), so it "
                                 "requires user confirmation.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [projectRoot](const std::string& argumentsJson) {
            ToolResult result;

            std::string name;
            std::string directory = "source/game/main_module";

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                const QJsonObject args = doc.object();
                name = args.value("name").toString().toStdString();
                if (args.contains("directory") && !args.value("directory").toString().isEmpty()) {
                    directory = args.value("directory").toString().toStdString();
                }
            }

            if (name.empty()) {
                result.isError = true;
                result.content = "Component name is required.";
                return result;
            }

            const std::string resolvedDir = resolveProjectPath(projectRoot, directory);
            if (resolvedDir.empty()) {
                result.isError = true;
                result.content = "Invalid or unsafe directory: " + directory;
                return result;
            }

            const QString baseDir = QString::fromStdString(resolvedDir);
            const QString headerPath = baseDir + "/" + QString::fromStdString(lowerFirst(name)) + ".h";
            const QString sourcePath = baseDir + "/" + QString::fromStdString(lowerFirst(name)) + ".cpp";
            const QString modulePath = baseDir + "/module.cpp";

            const QString header = QStringLiteral(
                "// Copyright 2024 N-GINN LLC. All rights reserved.\n"
                "\n"
                "#pragma once\n"
                "#include \"nau/scene/components/component.h\"\n"
                "#include \"nau/scene/components/component_life_cycle.h\"\n"
                "#include \"nau/scene/scene_object.h\"\n"
                "\n"
                "class %1 final : public nau::scene::Component,\n"
                "                    public nau::scene::IComponentUpdate\n"
                "{\n"
                "    NAU_OBJECT(%1, nau::scene::Component, nau::scene::IComponentUpdate)\n"
                "    NAU_DECLARE_DYNAMIC_OBJECT\n"
                "\n"
                "    NAU_CLASS_FIELDS(\n"
                "        CLASS_NAMED_FIELD(m_speed, \"speed\")\n"
                "    )\n"
                "\n"
                "    void updateComponent(float dt) override;\n"
                "\n"
                "public:\n"
                "    void setSpeed(float speed);\n"
                "\n"
                "private:\n"
                "    float m_speed = 1.0f;\n"
                "};\n").arg(QString::fromStdString(name));

            const QString source = QStringLiteral(
                "// Copyright 2024 N-GINN LLC. All rights reserved.\n"
                "\n"
                "#include \"%2.h\"\n"
                "\n"
                "NAU_IMPLEMENT_DYNAMIC_OBJECT(%1)\n"
                "\n"
                "void %1::updateComponent(float dt)\n"
                "{\n"
                "    // TODO: implement the component update.\n"
                "}\n"
                "\n"
                "void %1::setSpeed(float speed)\n"
                "{\n"
                "    value_changes_scope;\n"
                "    m_speed = speed;\n"
                "}\n").arg(QString::fromStdString(name), QString::fromStdString(lowerFirst(name)));

            std::string error;
            if (!writeFile(headerPath, header, error)) {
                result.isError = true;
                result.content = error;
                return result;
            }
            if (!writeFile(sourcePath, source, error)) {
                result.isError = true;
                result.content = error;
                return result;
            }

            // Register the component in the game module (append include + addClass).
            bool registered = false;
            QFile moduleFile(modulePath);
            if (moduleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
                QString moduleContent = QString::fromUtf8(moduleFile.readAll());
                moduleFile.close();

                const QString includeLine = QStringLiteral("#include \"%1.h\"").arg(QString::fromStdString(lowerFirst(name)));
                const QString includeAnchor = QStringLiteral("#include \"mover.h\"");
                if (!moduleContent.contains(includeLine) && moduleContent.contains(includeAnchor)) {
                    moduleContent.replace(includeAnchor,
                                          includeAnchor + "\n" + includeLine);
                }

                const QString addClassLine = QStringLiteral("nau::getServiceProvider().addClass<%1>();").arg(QString::fromStdString(name));
                const QString addClassAnchor = QStringLiteral("nau::getServiceProvider().addClass<MyMover>();");
                if (!moduleContent.contains(addClassLine) && moduleContent.contains(addClassAnchor)) {
                    moduleContent.replace(addClassAnchor,
                                          addClassAnchor + "\n        " + addClassLine);
                }

                // Consider the component registered only when both the include and the
                // registration line are present after the insertion attempt.
                registered = moduleContent.contains(includeLine) && moduleContent.contains(addClassLine);

                if (moduleFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    moduleFile.write(moduleContent.toUtf8());
                    moduleFile.close();
                }
            }

            result.summary = "component '" + name + "' scaffolded";
            result.content = "Component '" + name + "' created at " + directory + "/" + lowerFirst(name)
                + ".h/.cpp" + (registered ? " and registered in the game module."
                                          : " (registration anchors not found in module.cpp - register it manually).");
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
