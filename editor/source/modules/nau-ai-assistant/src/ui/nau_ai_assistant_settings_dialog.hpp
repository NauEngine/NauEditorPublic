// nau_ai_assistant_settings_dialog.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Profile management dialog: list of provider profiles + edit form + global
// context token limit. Works on a local copy and commits only on Save.

#pragma once

#include "ui/nau_ai_assistant_settings.hpp"

#include "baseWidgets/nau_widget.hpp"

#include <QHash>
#include <QPointer>
#include <QSet>
#include <QVector>

#include <thread>


class NauLabel;
class NauLineEdit;
class NauSpinBox;
class NauComboBox;
class NauPrimaryButton;
class NauSecondaryButton;
class QListWidget;


// ** NauAIAssistantSettingsDialog

class NauAIAssistantSettingsDialog final : public NauDialog
{
    Q_OBJECT

public:
    explicit NauAIAssistantSettingsDialog(QWidget* parent = nullptr);
    ~NauAIAssistantSettingsDialog() override;

private:
    void loadProfiles();
    void saveFormToWorkingCopy();
    void loadForm(const AiProfile& profile);
    void validateForm();
    void updateProviderInfo(const QString& baseUrl);
    void commitToStorage();

    void handleAdd();
    void handleRemove();
    void handleDuplicate();
    void handleProfileSelectionChanged();
    void handleTestConnection();

private:
    QListWidget* m_profileList = nullptr;
    NauLineEdit* m_nameEdit = nullptr;
    NauLineEdit* m_baseUrlEdit = nullptr;
    NauLineEdit* m_modelEdit = nullptr;
    NauComboBox* m_qualityCombo = nullptr;
    NauLineEdit* m_apiKeyEdit = nullptr;
    NauSpinBox* m_tokenLimitSpin = nullptr;
    NauLabel* m_statusLabel = nullptr;
    NauLabel* m_infoLabel = nullptr;
    NauSecondaryButton* m_testButton = nullptr;
    NauPrimaryButton* m_saveButton = nullptr;
    NauSecondaryButton* m_removeButton = nullptr;

    // Working copy; committed to storage only on Save.
    QVector<AiProfile> m_profiles;
    QHash<QString, QString> m_apiKeys;
    QSet<QString> m_removedIds;
    QString m_activeId;
    int m_tokenLimit = 128000;
    QString m_currentId;

    std::thread m_testThread;
};
