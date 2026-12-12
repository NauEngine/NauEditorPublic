// scene_query_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau/scene/scene.h"
#include "nau/scene/scene_manager.h"
#include "nau/scene/scene_object.h"
#include "nau/scene/world.h"
#include "nau/service/service_provider.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <cctype>
#include <sstream>
#include <string>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {
            "nameFilter": {"type": "string", "description": "Optional substring to filter objects by name"}
        }
    })json";


    std::string stringFromView(eastl::string_view view)
    {
        return std::string(view.data(), view.size());
    }


    std::string toLower(std::string value)
    {
        for (char& ch : value) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return value;
    }


    // Dumps a whole subtree (used once a node matches the filter).
    void dumpSubtree(nau::scene::SceneObject& object, const std::string& indent, std::ostringstream& out)
    {
        const auto children = object.getDirectChildObjects();
        out << indent << "- " << stringFromView(object.getName()) << " (children: " << children.size() << ")\n";
        for (auto* child : children) {
            if (child != nullptr) {
                dumpSubtree(*child, indent + "  ", out);
            }
        }
    }


    // Returns true if the subtree rooted at `object` contains a match.
    // A matched node is printed together with its full subtree; a non-matching
    // ancestor of a match is printed as a hierarchy path. Branches without any
    // match are pruned entirely.
    bool collectObject(nau::scene::SceneObject& object, const std::string& nameFilter,
                       const std::string& indent, std::ostringstream& out)
    {
        const std::string name = stringFromView(object.getName());
        const bool selfMatches = nameFilter.empty() || toLower(name).find(toLower(nameFilter)) != std::string::npos;

        if (selfMatches) {
            dumpSubtree(object, indent, out);
            return true;
        }

        std::ostringstream childOut;
        bool anyChildMatches = false;
        for (auto* child : object.getDirectChildObjects()) {
            if (child != nullptr && collectObject(*child, nameFilter, indent + "  ", childOut)) {
                anyChildMatches = true;
            }
        }

        if (anyChildMatches) {
            const auto children = object.getDirectChildObjects();
            out << indent << "- " << name << " (children: " << children.size() << ")\n";
            out << childOut.str();
            return true;
        }
        return false;
    }
}  // namespace


namespace Nau::AiTools
{
    void registerSceneQueryTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "query_scene";
        definition.description = "Enumerates the objects of the active engine scene(s) and returns "
                                 "a digest of their names and hierarchy. Optionally filters by name; "
                                 "the hierarchy (ancestors) is preserved for matched objects.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string& argumentsJson) {
            ToolResult result;

            std::string nameFilter;
            QJsonParseError parseError;
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(argumentsJson), &parseError);
            if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                nameFilter = doc.object().value("nameFilter").toString().toStdString();
            }

            auto* sceneManager = nau::getServiceProvider().find<nau::scene::ISceneManager>();
            if (sceneManager == nullptr) {
                result.isError = true;
                result.content = "Scene manager is not available.";
                return result;
            }

            nau::scene::IWorld& world = sceneManager->getDefaultWorld();
            const auto scenes = world.getScenes();
            if (scenes.empty()) {
                result.content = "No active scenes.";
                return result;
            }

            std::ostringstream out;
            bool anyMatch = false;
            for (const auto& sceneRef : scenes) {
                if (!sceneRef) {
                    continue;
                }

                std::ostringstream sceneOut;
                nau::scene::SceneObject& root = sceneRef->getRoot();
                if (collectObject(root, nameFilter, "", sceneOut)) {
                    anyMatch = true;
                    out << "Scene: " << stringFromView(sceneRef->getName()) << "\n";
                    out << sceneOut.str();
                }
            }

            if (!anyMatch) {
                result.content = nameFilter.empty() ? "No scene objects found."
                                                    : "No scene objects match the filter.";
                return result;
            }

            result.content = out.str();
            result.summary = "scene query result";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
