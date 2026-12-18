// scene_query_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau/nau_editor_plugin_manager.hpp"
#include "nau/nau_usd_scene_editor.hpp"
#include "nau/scene-manager/nau_usd_scene_manager.hpp"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>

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
            "nameFilter": {"type": "string", "description": "Optional substring to filter objects by display name"}
        }
    })json";


    std::string toLower(std::string value)
    {
        for (char& ch : value) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return value;
    }


    // The name the user sees in the outliner (displayName metadata, falling back
    // to the prim name), matching what the other USD-based tools use.
    std::string displayNameOf(const pxr::UsdPrim& prim)
    {
        const std::string displayName = prim.GetDisplayName();
        return displayName.empty() ? prim.GetName().GetString() : displayName;
    }


    // Recursively walks the USD prim hierarchy. A matched node is printed with its
    // subtree; a non-matching ancestor of a match is printed as a path; branches
    // without a match are pruned. Returns true if anything matched.
    bool collectPrim(const pxr::UsdPrim& prim, const std::string& nameFilter,
                     const std::string& indent, std::ostringstream& out)
    {
        const std::string name = displayNameOf(prim);
        const bool selfMatches = nameFilter.empty() || toLower(name).find(toLower(nameFilter)) != std::string::npos;

        std::ostringstream childOut;
        bool anyChildMatches = false;
        for (const pxr::UsdPrim& child : prim.GetAllChildren()) {
            if (collectPrim(child, nameFilter, indent + "  ", childOut)) {
                anyChildMatches = true;
            }
        }

        if (selfMatches || anyChildMatches) {
            out << indent << "- " << name
                << " | path: " << prim.GetPath().GetString()
                << " | type: " << prim.GetTypeName().GetString() << "\n";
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
        definition.description = "Enumerates the objects of the active USD scene and returns a digest of "
                                 "their display names, USD paths and prim types. Optionally filters by name; "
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

            auto* sceneEditor = Nau::EditorServiceProvider().find<NauUsdSceneEditorInterface>();
            if (sceneEditor == nullptr) {
                result.isError = true;
                result.content = "Scene editor is not available.";
                return result;
            }

            auto* usdSceneManager = dynamic_cast<NauUsdSceneManager*>(sceneEditor->sceneManager().get());
            if (usdSceneManager == nullptr) {
                result.isError = true;
                result.content = "USD scene manager is not available.";
                return result;
            }

            const pxr::UsdStageRefPtr stage = usdSceneManager->currentScene();
            if (!stage) {
                result.content = "No scene is open.";
                return result;
            }

            std::ostringstream out;
            bool anyMatch = false;
            for (const pxr::UsdPrim& rootChild : stage->GetPseudoRoot().GetAllChildren()) {
                if (collectPrim(rootChild, nameFilter, "", out)) {
                    anyMatch = true;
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
