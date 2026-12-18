// selection_info_tool.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_tools.hpp"

#include "nau/nau_editor_plugin_manager.hpp"
#include "nau/nau_usd_scene_editor.hpp"
#include "nau/selection/nau_usd_selection_container.hpp"

#include <pxr/usd/usd/prim.h>

#include <sstream>


namespace
{
    const char* schemaJson = R"json({
        "type": "object",
        "properties": {}
    })json";
}  // namespace


namespace Nau::AiTools
{
    void registerSelectionInfoTool(ToolRegistry& registry)
    {
        ToolDefinition definition;
        definition.name = "get_selection";
        definition.description = "Returns the list of currently selected scene objects: "
                                 "their names, USD paths and prim types.";
        definition.parametersJsonSchema = schemaJson;
        definition.requiresConfirm = false;

        ToolRegistry::Executor executor = [](const std::string&) {
            ToolResult result;

            auto* sceneEditor = Nau::EditorServiceProvider().find<NauUsdSceneEditorInterface>();
            if (sceneEditor == nullptr) {
                result.isError = true;
                result.content = "Scene editor is not available.";
                return result;
            }

            const NauUsdSelectionContainerPtr selectionContainer = sceneEditor->selectionContainer();
            if (selectionContainer == nullptr) {
                result.isError = true;
                result.content = "Selection container is not available.";
                return result;
            }

            const NauUsdPrimsSelection& selection = selectionContainer->selection();
            if (selection.empty()) {
                result.content = "No objects are currently selected.";
                return result;
            }

            std::ostringstream out;
            out << "Selected objects (" << selection.size() << "):\n";
            for (const auto& prim : selection) {
                if (!prim.IsValid()) {
                    continue;
                }
                // Prefer the display name (what the user sees in the outliner).
                const std::string displayName = prim.GetDisplayName().empty()
                    ? prim.GetName().GetString()
                    : prim.GetDisplayName();
                out << "- " << displayName
                    << " | path: " << prim.GetPath().GetString()
                    << " | type: " << prim.GetTypeName().GetString() << "\n";
            }

            result.content = out.str();
            result.summary = std::to_string(selection.size()) + " selected objects";
            return result;
        };

        registry.registerTool(std::move(definition), std::move(executor));
    }
}  // namespace Nau::AiTools
