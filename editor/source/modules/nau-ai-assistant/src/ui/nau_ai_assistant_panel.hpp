// nau_ai_assistant_panel.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// The "AI Assistant" dock panel: provider profiles, chat with markdown and
// code blocks, tool result rows, confirm cards, slash commands.

#pragma once

#include "baseWidgets/nau_widget.hpp"

#include <QPair>
#include <QVector>

#include <memory>
#include <string>


class AgentSession;
class ToolRegistry;
class NauBuildController;
class NauEditorInterface;
class NauLabel;
class NauPrimaryButton;
class NauSecondaryButton;
class NauToolButton;
class NauFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTextBrowser;


// ** NauAIAssistantPanel

class NauAIAssistantPanel final : public NauWidget
{
    Q_OBJECT

public:
    explicit NauAIAssistantPanel(NauEditorInterface* mainEditor, QWidget* parent = nullptr);
    ~NauAIAssistantPanel() override;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    enum class Status
    {
        Ready,
        Streaming,
        Error,
        WaitingInput,
    };

    void buildUi();
    void buildSession();
    void handleSend();
    void handleStop();
    void openSettings();
    void syncBackendConfig();
    void refreshProfileUi();
    void refreshQualityUi();
    void showProfileMenu();
    void showQualityMenu();

    bool handleSlashCommand(const QString& text);
    void showHelpNote();
    void renderGuide();
    void showGuide();
    void closeGuide();
    void clearChat();
    QWidget* buildGuideContent(QWidget* parent, std::function<void()> onClose);

    void appendUserMessage(const QString& text);
    void appendAssistantMessage(const QString& markdown);
    void appendToolResult(const QString& toolName, const QString& summary, const QString& details);
    void appendSystemNote(const QString& text);
    void renderHistory();
    void addChatWidget(QWidget* widget);
    void renderAssistantSegments(QVBoxLayout* layout, const QString& markdown);
    void createAssistantSegment();
    void finalizeCurrentSegment();
    void updateMessageMaxWidths();
    void updateCodeBlockHeights();
    void applyChatIndent(QWidget* container, double indentFraction, bool isUserMessage);
    int chatWidth() const;
    void showConfirmCard(const QString& toolName, const QString& argumentsJson);
    void hideConfirmCard();
    void showQuestionCard(const QString& questionsJson);
    void hideQuestionCard();
    void scrollToBottom();
    void setStatus(Status status);
    void applyTheme();

    static QString qualityLabel(int index);

private:
    NauEditorInterface* m_mainEditor = nullptr;
    std::shared_ptr<ToolRegistry> m_toolRegistry;
    std::unique_ptr<AgentSession> m_session;
    std::unique_ptr<NauBuildController> m_buildController;
    std::string m_projectRoot;

    NauToolButton* m_profilePill = nullptr;
    NauToolButton* m_qualityPill = nullptr;
    NauLabel* m_statusDot = nullptr;
    NauLabel* m_statusLabel = nullptr;
    NauToolButton* m_settingsButton = nullptr;
    NauToolButton* m_helpButton = nullptr;

    NauScrollWidgetVertical* m_chatArea = nullptr;
    QStackedWidget* m_chatStack = nullptr;
    QWidget* m_guidePage = nullptr;

    NauFrame* m_confirmCard = nullptr;
    NauLabel* m_confirmLabel = nullptr;
    NauPrimaryButton* m_acceptButton = nullptr;
    NauSecondaryButton* m_rejectButton = nullptr;
    NauSecondaryButton* m_rejectAllButton = nullptr;

    // ask_user question card.
    NauFrame* m_questionCard = nullptr;
    QWidget* m_questionRowsContainer = nullptr;
    NauPrimaryButton* m_questionAnswerButton = nullptr;
    NauSecondaryButton* m_questionSkipButton = nullptr;
    QVector<NauLineEdit*> m_questionAnswers;  // one free-answer field per question
    QString m_pendingQuestionJson;

    NauLineEdit* m_input = nullptr;
    QPushButton* m_sendButton = nullptr;
    QWidget* m_footerWidget = nullptr;

    // Streaming assistant message (incremental append, re-rendered on finish).
    QWidget* m_currentAssistantContainer = nullptr;
    QLabel* m_currentAssistantView = nullptr;
    QString m_streamRaw;

    // Message containers with their max-width fraction, for resize updates.
    QVector<QPair<QWidget*, double>> m_messageContainers;
    QVector<QTextBrowser*> m_codeBlockBodies;

    bool m_autoRejectAll = false;
    bool m_streaming = false;
    bool m_guideShown = false;
};
