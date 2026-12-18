// nau_ai_assistant.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Module entry point: creates the AI Assistant dock panel and registers it
// with the editor window.

#pragma once

#include "nau/assets/nau_asset_editor.hpp"
#include "nau/assets/nau_file_types.hpp"
#include "nau/rtti/rtti_impl.h"

#include "nau_dock_manager.hpp"
#include "nau_dock_widget.hpp"


class NauAIAssistantPanel;


// ** NauAIAssistant

class NauAIAssistant final : public NauAssetEditorInterface
{
    NAU_CLASS_(NauAIAssistant, NauAssetEditorInterface)

public:
    NauAIAssistant() = default;
    ~NauAIAssistant() override;

    void initialize(NauEditorInterface* mainEditor) override;
    void terminate() override;
    void postInitialize() override;
    void preTerminate() override;

    void createAsset(const std::string&) override {}
    bool openAsset(const std::string&) override { return false; }
    bool saveAsset(const std::string&) override { return false; }

    std::string editorName() const override;
    NauEditorFileType assetType() const override;

private:
    NauEditorInterface* m_mainEditor = nullptr;
    NauDockManager* m_dockManager = nullptr;
    NauDockWidget* m_dockWidget = nullptr;
    NauAIAssistantPanel* m_panel = nullptr;
};
