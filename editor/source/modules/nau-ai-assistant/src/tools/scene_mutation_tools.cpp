// scene_mutation_tools.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Undo-safe scene mutations (create/delete object, set property) routed through
// the scene editor's command system (NauCommandStack).

#include "nau_ai_tools.hpp"

#include "nau/nau_editor_plugin_manager.hpp"
#include "nau/nau_usd_scene_editor.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <pxr/usd/usd/prim.h>

#include <string>


namespace
{
    const char* createSchema = R"json({
        "type": "object",
        "properties": {
            "name": {"type": "string", "description": "Name of the new scene object"},
            "typeName": {"type": "string", "description": "Prim type (default Xform)"},
            "parentPath": {"type": "string", "description": "USD path of the parent (default /Root)"}
        },
        "required": ["name"]
    })json";

    const char* deleteSchema = R"json({
        "type": "object",
        "properties": {
            "path": {"type": "string", "description": "USD path of the object to delete"}
        },
        "required": ["path"]
    })json";

    const char* propertySchema = R"json({
        "type": "object",
        "properties": {
            "path": {"type": "string", "description": "USD path of the object"},
            "property": {"type": "string", "description": "Property name, e.g. xformOp:translate to move an object"},
            "value": {"type": "string", "description": "Value: bool (true/false), number (5, -1.5), text, or vector in parentheses like (1.0, -2.5, 3)"}
        },
        "required": ["path", "property", "value"]
    })json";


    NauUsdSceneEditorInterface* sceneEditor()
    {
        return Nau::EditorServiceProvider().find<NauUsdSceneEditorInterface>();
    }
}  // namespace


namespace Nau::AiTools
{
    void registerSceneCreateObjectTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "scene_create_object";
        definition.description = "Creates a new scene object (undo-safe).";
        definition.parametersJsonSchema = createSchema;
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            auto* editor = sceneEditor();
            if (editor == nullptr) {
                result.isError = true;
                result.content = "Scene editor is not available.";
                return result;
            }

            std::string name;
            std::string typeName = "Xform";
            std::string parentPath = "/Root";

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                const QJsonObject args = doc.object();
                name = args.value("name").toString().toStdString();
                if (args.contains("typeName") && !args.value("typeName").toString().isEmpty()) {
                    typeName = args.value("typeName").toString().toStdString();
                }
                if (args.contains("parentPath") && !args.value("parentPath").toString().isEmpty()) {
                    parentPath = args.value("parentPath").toString().toStdString();
                }
            }

            if (name.empty()) {
                result.isError = true;
                result.content = "Object name is required.";
                return result;
            }

            std::string uniquePath;
            const PXR_NS::UsdPrim prim = editor->createPrim(
                PXR_NS::SdfPath(parentPath), PXR_NS::TfToken(name), PXR_NS::TfToken(typeName), false, uniquePath);

            if (!prim.IsValid()) {
                result.isError = true;
                result.content = "Failed to create the scene object.";
                return result;
            }

            result.summary = "created '" + name + "'";
            result.content = "Scene object '" + name + "' created at " + uniquePath + " (type " + typeName + ").";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }

    void registerSceneDeleteObjectTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "scene_delete_object";
        definition.description = "Deletes a scene object by its USD path (undo-safe).";
        definition.parametersJsonSchema = deleteSchema;
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            auto* editor = sceneEditor();
            if (editor == nullptr) {
                result.isError = true;
                result.content = "Scene editor is not available.";
                return result;
            }

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                result.isError = true;
                result.content = "Invalid arguments JSON.";
                return result;
            }

            const std::string path = doc.object().value("path").toString().toStdString();
            if (path.empty()) {
                result.isError = true;
                result.content = "Object path is required.";
                return result;
            }

            editor->removePrim(path);

            result.summary = "deleted '" + path + "'";
            result.content = "Scene object '" + path + "' deleted.";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }

    void registerSceneSetPropertyTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "scene_set_property";
        definition.description = "Sets a property on a scene object by its USD path (undo-safe). "
                                 "To move an object set xformOp:translate to a vector in parentheses, "
                                 "e.g. value \"(-2.5, -1.68, -6.04)\". Never edit scene files to move objects.";
        definition.parametersJsonSchema = propertySchema;
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            auto* editor = sceneEditor();
            if (editor == nullptr) {
                result.isError = true;
                result.content = "Scene editor is not available.";
                return result;
            }

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                result.isError = true;
                result.content = "Invalid arguments JSON.";
                return result;
            }

            const QJsonObject args = doc.object();
            const std::string path = args.value("path").toString().toStdString();
            const std::string property = args.value("property").toString().toStdString();
            const std::string value = args.value("value").toString().toStdString();

            if (path.empty() || property.empty()) {
                result.isError = true;
                result.content = "Object path and property name are required.";
                return result;
            }

            editor->setPrimProperty(path, property, value);

            result.summary = "set " + property + " on '" + path + "'";
            result.content = "Property '" + property + "' set to '" + value + "' on '" + path + "'.";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
    void registerSceneMoveObjectTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "scene_move_object";
        definition.description = "Moves a scene object to the given world position (undo-safe). "
                                 "Always use this to move objects; never edit scene files for that.";
        definition.parametersJsonSchema = R"json({
            "type": "object",
            "properties": {
                "path": {"type": "string", "description": "USD path of the object to move"},
                "x": {"type": "number", "description": "Target X coordinate"},
                "y": {"type": "number", "description": "Target Y coordinate"},
                "z": {"type": "number", "description": "Target Z coordinate"}
            },
            "required": ["path", "x", "y", "z"]
        })json";
        definition.requiresConfirm = true;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            auto* editor = sceneEditor();
            if (editor == nullptr) {
                result.isError = true;
                result.content = "Scene editor is not available.";
                return result;
            }

            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                result.isError = true;
                result.content = "Invalid arguments JSON.";
                return result;
            }

            const QJsonObject args = doc.object();
            const std::string path = args.value("path").toString().toStdString();
            const double x = args.value("x").toDouble();
            const double y = args.value("y").toDouble();
            const double z = args.value("z").toDouble();

            if (path.empty()) {
                result.isError = true;
                result.content = "Object path is required.";
                return result;
            }

            if (!editor->movePrim(path, x, y, z)) {
                result.isError = true;
                result.content = "Failed to move '" + path + "' (object not found).";
                return result;
            }

            result.summary = "moved '" + path + "'";
            result.content = "Scene object '" + path + "' moved to (" + std::to_string(x) + ", "
                + std::to_string(y) + ", " + std::to_string(z) + ").";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
