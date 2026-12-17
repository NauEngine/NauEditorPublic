// nau_ai_assistant.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_assistant.hpp"

#include "ui/nau_ai_assistant_panel.hpp"
#include "tools/nau_ai_tools.hpp"

#include "nau/app/nau_editor_window_interface.hpp"

#include <string>


// ** NauAIAssistant

NauAIAssistant::~NauAIAssistant() = default;

void NauAIAssistant::initialize(NauEditorInterface* mainEditor)
{
    m_mainEditor = mainEditor;
    if (m_mainEditor != nullptr) {
        m_dockManager = m_mainEditor->mainWindow().dockManager();
    }
}

void NauAIAssistant::terminate()
{
    // TODO: Reset resources
}

void NauAIAssistant::postInitialize()
{
    if (m_dockManager == nullptr) {
        return;
    }

    // Subscribe to the build logger as early as possible so build messages are
    // captured before the first get_build_log call.
    Nau::AiTools::initializeBuildLogBuffer();

    m_dockWidget = new NauDockWidget(QObject::tr("AI Assistant"), nullptr);
    m_dockWidget->setObjectName("DockAIAssistant");
    m_dockWidget->setMinimumSizeHintMode(ads::CDockWidget::MinimumSizeHintFromContent);
    m_dockWidget->setMinimumWidth(360);

    m_panel = new NauAIAssistantPanel(m_mainEditor, nullptr);
    m_dockWidget->setWidget(m_panel);

    // Add the assistant as a tab in the existing Inspector / Scene Settings dock
    // instead of a separate oversized panel; fall back to a right-side dock if
    // the inspector dock is not available.
    if (auto* inspectorDock = m_dockManager->findDockWidget(QStringLiteral("DockInspector"))) {
        if (inspectorDock->dockAreaWidget() != nullptr) {
            m_dockManager->addDockWidgetTabToArea(m_dockWidget, inspectorDock->dockAreaWidget());
        } else {
            m_dockManager->addDockWidget(ads::RightDockWidgetArea, m_dockWidget);
        }
    } else {
        m_dockManager->addDockWidget(ads::RightDockWidgetArea, m_dockWidget);
    }

    if (m_mainEditor != nullptr) {
        m_mainEditor->mainWindow().registerDockWidgetInViewMenu(m_dockWidget);
    }
}

void NauAIAssistant::preTerminate()
{
    // TODO: unbind ui from the editor window
}

std::string NauAIAssistant::editorName() const
{
    return "AI Assistant";
}

NauEditorFileType NauAIAssistant::assetType() const
{
    return NauEditorFileType::Unrecognized;
}
