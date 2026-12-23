// nau_ai_assistant_settings_dialog.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_assistant_settings_dialog.hpp"

#include "baseWidgets/nau_buttons.hpp"
#include "baseWidgets/nau_label.hpp"
#include "themes/nau_theme.hpp"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QMetaObject>
#include <QSettings>
#include <QUuid>
#include <QVBoxLayout>

#include <string>


// ** NauAIAssistantSettingsDialog

NauAIAssistantSettingsDialog::NauAIAssistantSettingsDialog(QWidget* parent)
    : NauDialog(parent)
{
    setWindowTitle(tr("AI Assistant Settings"));
    setModal(true);
    setMinimumSize(980, 620);

    auto& theme = Nau::Theme::current();
    const NauPalette palette = theme.paletteLogger();
    const QColor accent = theme.colorAccent();
    const QString raised = palette.brush(NauPalette::Role::BackgroundHeader).color().name();
    const QString borderColor = palette.brush(NauPalette::Role::BackgroundHeader).color().darker(120).name();
    const QString bgDark = palette.brush(NauPalette::Role::Background).color().darker(115).name();
    const QString dim = palette.color(NauPalette::Role::Foreground).name();
    const QString bright = palette.color(NauPalette::Role::ForegroundBrightText).name();
    const QString accentName = accent.name();
    const QString accentSoft = QStringLiteral("rgba(%1, %2, %3, 26)").arg(accent.red()).arg(accent.green()).arg(accent.blue());

    // Small-caps section label factory.
    auto makeSectionLabel = [&](const QString& text, QWidget* parent) {
        auto* label = new NauLabel(text.toUpper(), parent);
        label->setStyleSheet(QString("background: transparent; border: none; color: %1; font-size: 11px; letter-spacing: 0.4px;").arg(dim));
        return label;
    };

    auto* rootLayout = new NauLayoutVertical(this);
    rootLayout->setContentsMargins(16, 16, 16, 16);
    rootLayout->setSpacing(12);

    auto* bodyLayout = new NauLayoutHorizontal;
    bodyLayout->setSpacing(16);
    rootLayout->addLayout(bodyLayout, 1);

    // ---- Left: profiles ----
    auto* leftLayout = new NauLayoutVertical;
    leftLayout->setSpacing(8);
    leftLayout->addWidget(makeSectionLabel(tr("Profiles"), this));

    m_profileList = new QListWidget(this);
    m_profileList->setObjectName(QStringLiteral("aiProfileList"));
    m_profileList->setFocusPolicy(Qt::NoFocus);
    m_profileList->setMinimumWidth(240);
    m_profileList->setMaximumWidth(300);
    m_profileList->setStyleSheet(QString(
        "QListWidget#aiProfileList { background: transparent; border: none; }\n"
        "QListWidget#aiProfileList::item { padding: 8px 10px; border-radius: 6px; }\n"
        "QListWidget#aiProfileList::item:selected { background: %1; border-left: 3px solid %2; }\n"
        "QListWidget#aiProfileList::item:hover { background: rgba(255, 255, 255, 8); }")
        .arg(accentSoft, accentName));
    leftLayout->addWidget(m_profileList, 1);

    auto* listButtons = new NauLayoutHorizontal;
    listButtons->setSpacing(6);
    auto* addButton = new NauPrimaryButton(this);
    addButton->setText(tr("Add"));
    auto* duplicateButton = new NauSecondaryButton(this);
    duplicateButton->setText(tr("Duplicate"));
    m_removeButton = new NauSecondaryButton(this);
    m_removeButton->setText(tr("Remove"));
    listButtons->addWidget(addButton);
    listButtons->addWidget(duplicateButton);
    listButtons->addWidget(m_removeButton);
    leftLayout->addLayout(listButtons);

    bodyLayout->addLayout(leftLayout);

    // ---- Right: form in a card ----
    auto* formCard = new NauFrame(this);
    formCard->setObjectName(QStringLiteral("aiProfileForm"));
    formCard->setStyleSheet(QString(
        "QFrame#aiProfileForm { background-color: %1; border: 1px solid %2; border-radius: 8px; }\n"
        "QFrame#aiProfileForm QLineEdit { background-color: %3; border: 1px solid %2; border-radius: 6px; padding: 6px 10px; color: %4; }\n"
        "QFrame#aiProfileForm QComboBox { background-color: %3; border: 1px solid %2; border-radius: 6px; padding: 5px 10px; color: %4; }\n"
        "QFrame#aiProfileForm QSpinBox { background-color: %3; border: 1px solid %2; border-radius: 6px; padding: 4px 8px; color: %4; }")
        .arg(raised, borderColor, bgDark, bright));
    auto* formLayout = new NauLayoutVertical(formCard);
    formLayout->setContentsMargins(16, 14, 16, 14);
    formLayout->setSpacing(10);

    formLayout->addWidget(makeSectionLabel(tr("Profile parameters"), formCard));

    auto* form = new QGridLayout;
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(10);
    form->setColumnMinimumWidth(0, 110);

    auto makeFieldLabel = [&](const QString& text, QWidget* parent) {
        auto* label = new NauLabel(text, parent);
        label->setStyleSheet(QString("background: transparent; border: none; color: %1;").arg(dim));
        return label;
    };

    m_nameEdit = new NauLineEdit(formCard);
    m_baseUrlEdit = new NauLineEdit(formCard);
    m_modelEdit = new NauLineEdit(formCard);

    m_qualityCombo = new NauComboBox(formCard);
    m_qualityCombo->setMinimumWidth(160);
    m_qualityCombo->addItem(tr("Fast"));
    m_qualityCombo->addItem(tr("Balanced"));
    m_qualityCombo->addItem(tr("Creative"));

    m_apiKeyEdit = new NauLineEdit(formCard);
    m_apiKeyEdit->setEchoMode(QLineEdit::Password);

    int row = 0;
    form->addWidget(makeFieldLabel(tr("Name"), formCard), row, 0);
    form->addWidget(m_nameEdit, row++, 1);
    form->addWidget(makeFieldLabel(tr("Base URL"), formCard), row, 0);
    form->addWidget(m_baseUrlEdit, row++, 1);
    form->addWidget(makeFieldLabel(tr("Model"), formCard), row, 0);
    form->addWidget(m_modelEdit, row++, 1);
    form->addWidget(makeFieldLabel(tr("Quality"), formCard), row, 0);
    form->addWidget(m_qualityCombo, row++, 1);
    form->addWidget(makeFieldLabel(tr("API Key"), formCard), row, 0);
    form->addWidget(m_apiKeyEdit, row++, 1);
    formLayout->addLayout(form);

    // Test connection: secondary button with an inline status line.
    auto* testRow = new NauLayoutHorizontal;
    testRow->setSpacing(10);
    m_testButton = new NauSecondaryButton(formCard);
    m_testButton->setText(tr("Test connection"));
    m_testButton->setMinimumWidth(170);
    testRow->addWidget(m_testButton);

    m_statusLabel = new NauLabel(QString(), formCard);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(QString("background: transparent; border: none; color: %1;").arg(dim));
    testRow->addWidget(m_statusLabel, 1);
    formLayout->addLayout(testRow);

    // Provider-specific connection and usage notes, shown under the test button.
    m_infoLabel = new NauLabel(QString(), formCard);
    m_infoLabel->setWordWrap(true);
    m_infoLabel->setStyleSheet(QString("background: transparent; border: none; color: %1; font-size: 11px;").arg(dim));
    formLayout->addWidget(m_infoLabel);

    formLayout->addStretch(1);
    bodyLayout->addWidget(formCard, 1);

    // ---- Bottom: token limit + actions ----
    auto* bottomLayout = new NauLayoutHorizontal;
    bottomLayout->setSpacing(8);

    auto* limitLabel = makeFieldLabel(tr("Context token limit"), this);
    bottomLayout->addWidget(limitLabel);

    m_tokenLimitSpin = new NauSpinBox(this);
    m_tokenLimitSpin->setRange(1000, 10000000);
    m_tokenLimitSpin->setMinimumWidth(110);
    bottomLayout->addWidget(m_tokenLimitSpin);

    bottomLayout->addStretch(1);

    auto* cancelButton = new NauSecondaryButton(this);
    cancelButton->setText(tr("Cancel"));
    bottomLayout->addWidget(cancelButton);

    m_saveButton = new NauPrimaryButton(this);
    m_saveButton->setText(tr("Save"));
    bottomLayout->addWidget(m_saveButton);

    rootLayout->addLayout(bottomLayout);

    connect(addButton, &NauPrimaryButton::clicked, this, &NauAIAssistantSettingsDialog::handleAdd);
    connect(duplicateButton, &NauSecondaryButton::clicked, this, &NauAIAssistantSettingsDialog::handleDuplicate);
    connect(m_removeButton, &NauSecondaryButton::clicked, this, &NauAIAssistantSettingsDialog::handleRemove);
    connect(m_profileList, &QListWidget::currentRowChanged, this, &NauAIAssistantSettingsDialog::handleProfileSelectionChanged);
    connect(m_testButton, &NauSecondaryButton::clicked, this, &NauAIAssistantSettingsDialog::handleTestConnection);
    connect(cancelButton, &NauSecondaryButton::clicked, this, &NauAIAssistantSettingsDialog::reject);
    connect(m_saveButton, &NauPrimaryButton::clicked, this, [this]() {
        saveFormToWorkingCopy();
        if (m_saveButton->isEnabled()) {
            commitToStorage();
            accept();
        }
    });

    // Re-validate as the form changes.
    connect(m_nameEdit, &NauLineEdit::textChanged, this, &NauAIAssistantSettingsDialog::validateForm);
    connect(m_baseUrlEdit, &NauLineEdit::textChanged, this, &NauAIAssistantSettingsDialog::validateForm);
    connect(m_baseUrlEdit, &NauLineEdit::textChanged, this, [this]() {
        updateProviderInfo(m_baseUrlEdit->text());
    });
    connect(m_modelEdit, &NauLineEdit::textChanged, this, &NauAIAssistantSettingsDialog::validateForm);

    m_tokenLimit = AiAssistantSettingsStorage::tokenLimit();
    m_tokenLimitSpin->setValue(m_tokenLimit);
    loadProfiles();
}

NauAIAssistantSettingsDialog::~NauAIAssistantSettingsDialog()
{
    if (m_testThread.joinable()) {
        m_testThread.join();
    }
}

void NauAIAssistantSettingsDialog::loadProfiles()
{
    m_profiles = AiAssistantSettingsStorage::profiles();
    m_activeId = AiAssistantSettingsStorage::activeProfile().id;
    for (const auto& profile : m_profiles) {
        m_apiKeys[profile.id] = AiAssistantSettingsStorage::apiKeyFor(profile.id);
    }

    m_profileList->clear();
    for (const auto& profile : m_profiles) {
        m_profileList->addItem(profile.name.isEmpty() ? profile.model : profile.name);
    }

    int activeIndex = 0;
    for (int i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].id == m_activeId) {
            activeIndex = i;
            break;
        }
    }

    if (!m_profiles.isEmpty()) {
        m_profileList->setCurrentRow(activeIndex);
    }

    m_removeButton->setEnabled(m_profiles.size() > 1);
}

void NauAIAssistantSettingsDialog::saveFormToWorkingCopy()
{
    if (m_currentId.isEmpty()) {
        return;
    }
    for (auto& profile : m_profiles) {
        if (profile.id == m_currentId) {
            profile.name = m_nameEdit->text();
            profile.baseUrl = m_baseUrlEdit->text();
            profile.model = m_modelEdit->text();
            profile.quality = m_qualityCombo->currentIndex();
            m_apiKeys[profile.id] = m_apiKeyEdit->text();
            break;
        }
    }
}

void NauAIAssistantSettingsDialog::loadForm(const AiProfile& profile)
{
    m_currentId = profile.id;
    m_nameEdit->setText(profile.name);
    m_baseUrlEdit->setText(profile.baseUrl);
    m_modelEdit->setText(profile.model);
    m_qualityCombo->setCurrentIndex(profile.quality >= 0 && profile.quality < 3 ? profile.quality : 1);
    m_apiKeyEdit->setText(m_apiKeys.value(profile.id));
    validateForm();
    updateProviderInfo(profile.baseUrl);
}

void NauAIAssistantSettingsDialog::validateForm()
{
    const bool valid = !m_nameEdit->text().trimmed().isEmpty()
        && !m_baseUrlEdit->text().trimmed().isEmpty()
        && !m_modelEdit->text().trimmed().isEmpty();
    m_saveButton->setEnabled(valid);
}

void NauAIAssistantSettingsDialog::updateProviderInfo(const QString& baseUrl)
{
    if (!m_infoLabel) {
        return;
    }

    const QString host = baseUrl.toLower();
    QString info;

    if (host.contains(QStringLiteral("gigachat"))) {
        info = tr("GigaChat uses OAuth 2.0. Paste the access token into API Key (not a plain key). "
                  "Get it by exchanging client_id/client_secret at ngw.devices.sberbank.ru:9443/api/v2/oauth.");
    } else if (host.contains(QStringLiteral("anthropic"))) {
        info = tr("Anthropic's OpenAI-compatible layer supports chat, but tool calling is partial: "
                  "the agent may not be able to use its tools.");
    } else if (host.contains(QStringLiteral("localhost")) || host.contains(QStringLiteral("127.0.0.1"))) {
        info = tr("Local server. No API Key required - leave the field empty.");
    } else {
        info = tr("Standard OpenAI-compatible endpoint. Paste the provider's API Key.");
    }

    m_infoLabel->setText(info);
}

void NauAIAssistantSettingsDialog::commitToStorage()
{
    // Delete removed profiles first.
    for (const QString& id : m_removedIds) {
        AiAssistantSettingsStorage::removeProfile(id);
    }

    // Upsert the remaining profiles.
    for (const auto& profile : m_profiles) {
        AiAssistantSettingsStorage::saveProfile(profile);
        AiAssistantSettingsStorage::saveApiKey(profile.id, m_apiKeys.value(profile.id));
    }

    // Active profile: keep the previous active if it still exists.
    QString activeId = m_activeId;
    bool activeStillExists = false;
    for (const auto& profile : m_profiles) {
        if (profile.id == activeId) {
            activeStillExists = true;
            break;
        }
    }
    if (!activeStillExists && !m_profiles.isEmpty()) {
        activeId = m_profiles.first().id;
    }
    if (!activeId.isEmpty()) {
        AiAssistantSettingsStorage::setActiveProfile(activeId);
    }

    AiAssistantSettingsStorage::setTokenLimit(m_tokenLimitSpin->value());
}

void NauAIAssistantSettingsDialog::handleAdd()
{
    saveFormToWorkingCopy();

    AiProfile profile;
    profile.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    profile.name = tr("New Profile");
    profile.baseUrl = QStringLiteral("https://api.deepseek.com");
    profile.model = QStringLiteral("deepseek-chat");
    profile.quality = 1;

    m_profiles.push_back(profile);
    m_apiKeys[profile.id] = QString();
    m_profileList->addItem(profile.name);
    m_profileList->setCurrentRow(m_profiles.size() - 1);
    m_removeButton->setEnabled(m_profiles.size() > 1);
}

void NauAIAssistantSettingsDialog::handleRemove()
{
    const int index = m_profileList->currentRow();
    if (index < 0 || index >= m_profiles.size()) {
        return;
    }
    if (m_profiles.size() <= 1) {
        return;  // Never remove the last profile.
    }

    const AiProfile profile = m_profiles[index];
    const QMessageBox::StandardButton result = QMessageBox::question(
        this, tr("Remove profile"),
        tr("Remove profile \"%1\"? Its API key will be deleted from the system credential store.").arg(profile.name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (result != QMessageBox::Yes) {
        return;
    }

    m_removedIds.insert(profile.id);
    m_apiKeys.remove(profile.id);
    m_profiles.removeAt(index);
    delete m_profileList->takeItem(index);

    if (m_currentId == profile.id) {
        m_currentId.clear();
    }
    if (!m_profiles.isEmpty() && m_profileList->currentRow() < 0) {
        m_profileList->setCurrentRow(0);
    }
    m_removeButton->setEnabled(m_profiles.size() > 1);
}

void NauAIAssistantSettingsDialog::handleDuplicate()
{
    const int index = m_profileList->currentRow();
    if (index < 0 || index >= m_profiles.size()) {
        return;
    }
    saveFormToWorkingCopy();

    AiProfile copy = m_profiles[index];
    copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    copy.name += tr(" (copy)");
    m_apiKeys[copy.id] = m_apiKeys.value(m_profiles[index].id);

    m_profiles.push_back(copy);
    m_profileList->addItem(copy.name);
    m_profileList->setCurrentRow(m_profiles.size() - 1);
    m_removeButton->setEnabled(m_profiles.size() > 1);

    m_statusLabel->setText(tr("Duplicated profile \"%1\"; its API key was copied.").arg(m_profiles[index].name));
}

void NauAIAssistantSettingsDialog::handleProfileSelectionChanged()
{
    saveFormToWorkingCopy();
    const int index = m_profileList->currentRow();
    if (index < 0 || index >= m_profiles.size()) {
        return;
    }
    loadForm(m_profiles[index]);
}

void NauAIAssistantSettingsDialog::handleTestConnection()
{
    saveFormToWorkingCopy();

    if (m_testThread.joinable()) {
        m_testThread.join();
    }

    const int index = m_profileList->currentRow();
    if (index < 0 || index >= m_profiles.size()) {
        return;
    }
    const AiProfile testProfile = m_profiles[index];
    const QString apiKey = m_apiKeys.value(testProfile.id);

    m_testButton->setEnabled(false);
    m_statusLabel->setText(tr("Testing connection..."));

    QPointer<NauAIAssistantSettingsDialog> self(this);
    m_testThread = std::thread([self, testProfile, apiKey]() {
        const QString error = AiAssistantSettingsStorage::testConnection(testProfile, apiKey);

        if (self) {
            QMetaObject::invokeMethod(self, [self, error, profileId = testProfile.id]() {
                if (!self) {
                    return;
                }
                self->m_testButton->setEnabled(true);
                if (error.isEmpty()) {
                    self->m_statusLabel->setText(self->tr("Connection OK."));
                    self->m_statusLabel->setStyleSheet(QString("background: transparent; border: none; color: %1;")
                        .arg(Nau::Theme::current().colorSuccess().name()));
                    QSettings().setValue(QStringLiteral("AiAssistant/%1/connectionOk").arg(profileId), true);
                } else {
                    self->m_statusLabel->setText(error);
                    self->m_statusLabel->setStyleSheet(QString("background: transparent; border: none; color: %1;")
                        .arg(Nau::Theme::current().colorDanger().name()));
                }
            }, Qt::QueuedConnection);
        }
    });
}
