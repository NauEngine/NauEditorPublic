// nau_ai_assistant_panel.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_assistant_panel.hpp"

#include "agent/agent_session.hpp"
#include "agent/tool_registry.hpp"
#include "backend/openai_compatible_backend.hpp"
#include "baseWidgets/nau_buttons.hpp"
#include "baseWidgets/nau_label.hpp"
#include "themes/nau_theme.hpp"
#include "tools/nau_ai_tools.hpp"
#include "ui/nau_ai_assistant_settings.hpp"
#include "ui/nau_ai_assistant_settings_dialog.hpp"

#include "nau/app/nau_editor_interface.hpp"
#include "nau/project_build/nau_build_controller.hpp"
#include "nau_settings.hpp"
#include "project/nau_project.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QStackedWidget>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QButtonGroup>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <string>


namespace
{
    const char* qualityNames[] = {"Fast", "Balanced", "Creative"};
    constexpr int qualityCount = 3;
    constexpr double qualityTemperatures[] = {0.2, 0.7, 1.1};
    constexpr int messageSpacing = 14;
    // Side indent of a message row, as a fraction of the chat viewport width:
    // user messages are indented from the left, assistant messages from the right.
    constexpr double messageIndentFraction = 0.15;

    // ** NauChatBubble
    //
    // Chat bubble with per-corner radii painted manually: Qt style sheets turn
    // out to be unreliable for mixing rounded and square corners, so the
    // messenger-style square bottom-right corner is drawn explicitly.
    class NauChatBubble : public NauFrame
    {
    public:
        using NauFrame::NauFrame;

        void setColors(const QColor& background, const QColor& border)
        {
            m_background = background;
            m_border = border;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);

            const qreal r = 10.0;
            const QRectF rc = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            const qreal x = rc.x(), y = rc.y(), w = rc.width(), h = rc.height();

            QPainterPath path;
            path.moveTo(x + r, y);
            path.arcTo(x, y, 2 * r, 2 * r, 90, 90);              // top-left, rounded
            path.lineTo(x, y + h - r);
            path.arcTo(x, y + h - 2 * r, 2 * r, 2 * r, 180, 90); // bottom-left, rounded
            path.lineTo(x + w, y + h);                           // bottom-right: square
            path.lineTo(x + w, y + r);
            path.arcTo(x + w - 2 * r, y, 2 * r, 2 * r, 0, 90);   // top-right, rounded
            path.closeSubpath();

            painter.fillPath(path, m_background);
            painter.strokePath(path, QPen(m_border, 1));
        }

    private:
        QColor m_background;
        QColor m_border;
    };

    int clampQuality(int index)
    {
        return std::clamp(index, 0, qualityCount - 1);
    }

    double qualityTemperature(int index)
    {
        return qualityTemperatures[clampQuality(index)];
    }

    QString withAlpha(const QColor& color, int alpha)
    {
        // rgba() is parsed unambiguously by Qt stylesheets (unlike #AARRGGBB).
        return QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    }

    // Opaque blend of overlay over base, for custom-painted widgets that must
    // not depend on Qt background compositing.
    QColor blendOver(const QColor& base, const QColor& overlay, int alpha)
    {
        const double t = double(alpha) / 255.0;
        const double b = 1.0 - t;
        return QColor(int(base.red() * b + overlay.red() * t),
                      int(base.green() * b + overlay.green() * t),
                      int(base.blue() * b + overlay.blue() * t));
    }

    QString briefSummary(const QString& details)
    {
        QString first = details;
        const int newline = first.indexOf('\n');
        if (newline >= 0) {
            first = first.left(newline);
        }
        first = first.trimmed();
        if (first.size() > 80) {
            first = first.left(80) + QStringLiteral("...");
        }
        return first;
    }


    // A segment of assistant markdown: plain text or a fenced code block.
    struct MarkdownSegment
    {
        bool isCode = false;
        QString language;
        QString text;
    };


    QVector<MarkdownSegment> splitMarkdown(const QString& markdown)
    {
        QVector<MarkdownSegment> segments;
        const QStringList lines = markdown.split('\n');

        QString textBuffer;
        bool inCode = false;
        QString codeLang;
        QString codeBuffer;

        auto flushText = [&]() {
            if (!textBuffer.trimmed().isEmpty()) {
                segments.push_back({false, QString(), textBuffer});
            }
            textBuffer.clear();
        };
        auto flushCode = [&]() {
            segments.push_back({true, codeLang, codeBuffer});
            codeLang.clear();
            codeBuffer.clear();
        };

        for (const QString& line : lines) {
            if (!inCode && line.trimmed().startsWith(QStringLiteral("```"))) {
                flushText();
                inCode = true;
                codeLang = line.trimmed().mid(3).trimmed();
            } else if (inCode && line.trimmed().startsWith(QStringLiteral("```"))) {
                flushCode();
                inCode = false;
            } else if (inCode) {
                codeBuffer += line + '\n';
            } else {
                textBuffer += line + '\n';
            }
        }

        if (inCode) {
            flushCode();
        } else {
            flushText();
        }

        return segments;
    }


    // Minimal regex-based syntax highlighting (strings, comments, numbers,
    // keywords) producing HTML for a rich-text QLabel. No external dependencies.
    QString highlightCode(const QString& code)
    {
        const QString escaped = code.toHtmlEscaped();

        const QRegularExpression tokenRegex(
            QStringLiteral("\\/\\/.*|\\/\\*[\\s\\S]*?\\*\\/|\"[^\"\\\\]*(?:\\\\.[^\"\\\\]*)*\"|\\b\\d+(?:\\.\\d+)?\\b|\\b(?:int|float|double|char|bool|void|return|if|else|for|while|class|struct|const|auto|true|false|null|nullptr|new|delete|include|using|namespace|public|private|std|string|vector)\\b"));

        QString result;
        int last = 0;
        QRegularExpressionMatchIterator it = tokenRegex.globalMatch(escaped);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            result += escaped.mid(last, match.capturedStart() - last);

            const QString token = match.captured();
            QString color;
            if (token.startsWith(QStringLiteral("//")) || token.startsWith(QStringLiteral("/*"))) {
                color = QStringLiteral("#6a9955");  // comment
            } else if (token.startsWith('"')) {
                color = QStringLiteral("#ce9178");  // string
            } else if (token.at(0).isDigit()) {
                color = QStringLiteral("#dcdcaa");  // number
            } else {
                color = QStringLiteral("#569cd6");  // keyword
            }

            result += QStringLiteral("<span style=\"color:%1\">%2</span>").arg(color, token);
            last = match.capturedEnd();
        }
        result += escaped.mid(last);
        return result;
    }


    QWidget* createCodeBlock(QWidget* parent, const QString& language, const QString& code)
    {
        auto& theme = Nau::Theme::current();
        const NauPalette palette = theme.paletteLogger();
        const QColor codeBg = palette.brush(NauPalette::Role::Background).color().darker(150);
        const QColor headerBg = palette.brush(NauPalette::Role::Background).color().darker(175);
        const QColor borderColor = palette.color(NauPalette::Role::Foreground);
        const QColor dimColor = palette.color(NauPalette::Role::Foreground);

        auto* frame = new QFrame(parent);
        // Selector by object name: selector-less rules cascade onto child widgets.
        frame->setObjectName(QStringLiteral("aiCodeBlock"));
        frame->setStyleSheet(QString("QFrame#aiCodeBlock { background-color: %1; border: 1px solid %2; border-radius: 6px; }")
            .arg(codeBg.name(), borderColor.name()));
        auto* layout = new QVBoxLayout(frame);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        // Header: language/filename on the left, copy button on the right.
        auto* header = new QWidget(frame);
        header->setObjectName(QStringLiteral("aiCodeHeader"));
        header->setStyleSheet(QString("QWidget#aiCodeHeader { background-color: %1; border-bottom: 1px solid %2; }")
            .arg(headerBg.name(), borderColor.name()));
        auto* headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(10, 3, 6, 3);
        headerLayout->setSpacing(6);

        auto* langLabel = new QLabel(language.isEmpty() ? QStringLiteral("code") : language, header);
        langLabel->setStyleSheet(QString("background: transparent; border: none; color: %1; font-family: Consolas, monospace;").arg(dimColor.name()));
        headerLayout->addWidget(langLabel);
        headerLayout->addStretch(1);

        auto* copyButton = new NauToolButton(header);
        copyButton->setIcon(theme.iconLoggerCopy());
        copyButton->setToolTip(QObject::tr("Copy code"));
        headerLayout->addWidget(copyButton);
        layout->addWidget(header);

        auto* body = new QTextBrowser(frame);
        body->setReadOnly(true);
        body->setFrameShape(QFrame::NoFrame);
        body->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        body->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        body->setLineWrapMode(QTextEdit::NoWrap);
        body->setFont(theme.fontLogger());
        body->setStyleSheet(QString("background: transparent; border: none; color: %1;").arg(palette.color(NauPalette::Role::ForegroundBrightText).name()));
        body->setHtml(QStringLiteral("<pre>%1</pre>").arg(highlightCode(code)));
        body->setFixedHeight(int(body->document()->size().height()) + 4);
        layout->addWidget(body);

        QObject::connect(copyButton, &NauToolButton::clicked, [code]() {
            if (QClipboard* clipboard = QGuiApplication::clipboard()) {
                clipboard->setText(code);
            }
        });

        return frame;
    }
}  // namespace


// ** NauAIAssistantPanel

NauAIAssistantPanel::NauAIAssistantPanel(NauEditorInterface* mainEditor, QWidget* parent)
    : NauWidget(parent)
    , m_mainEditor(mainEditor)
{
    if (NauEditorInterface::currentProject() != nullptr) {
        m_projectRoot = NauEditorInterface::currentProject()->path().root().absolutePath().toStdString();
    }

    buildUi();
    buildSession();
}

NauAIAssistantPanel::~NauAIAssistantPanel() = default;

void NauAIAssistantPanel::resizeEvent(QResizeEvent* event)
{
    NauWidget::resizeEvent(event);
    updateMessageMaxWidths();
    updateCodeBlockHeights();
}

void NauAIAssistantPanel::showEvent(QShowEvent* event)
{
    NauWidget::showEvent(event);
    updateMessageMaxWidths();
    updateCodeBlockHeights();
}

int NauAIAssistantPanel::chatWidth() const
{
    if (m_chatArea != nullptr && m_chatArea->viewport() != nullptr) {
        const int w = m_chatArea->viewport()->width();
        if (w > 0) {
            return w;
        }
    }
    return width();
}

void NauAIAssistantPanel::buildUi()
{
    auto& theme = Nau::Theme::current();
    const NauPalette palette = theme.paletteLogger();

    auto* rootLayout = new NauLayoutVertical(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ---- Header ----
    auto* headerRow = new NauLayoutHorizontal;
    headerRow->setContentsMargins(8, 8, 8, 8);
    headerRow->setSpacing(6);

    m_profilePill = new NauToolButton(this);
    m_profilePill->setToolTip(tr("Provider profile"));
    headerRow->addWidget(m_profilePill);

    m_qualityPill = new NauToolButton(this);
    m_qualityPill->setToolTip(tr("Answer quality"));
    headerRow->addWidget(m_qualityPill);

    m_statusDot = new NauLabel(QString(), this);
    m_statusDot->setFixedSize(8, 8);
    headerRow->addWidget(m_statusDot, 0, Qt::AlignVCenter);

    m_statusLabel = new NauLabel(QString(), this);
    m_statusLabel->setFont(theme.fontStaticTextBase());
    headerRow->addWidget(m_statusLabel, 0, Qt::AlignVCenter);

    headerRow->addStretch(1);

    m_helpButton = new NauToolButton(this);
    m_helpButton->setIcon(theme.iconHelp());
    m_helpButton->setToolTip(tr("Guide"));
    headerRow->addWidget(m_helpButton);

    m_settingsButton = new NauToolButton(this);
    m_settingsButton->setIcon(theme.iconSettings());
    m_settingsButton->setToolTip(tr("AI Assistant Settings"));
    headerRow->addWidget(m_settingsButton);

    rootLayout->addLayout(headerRow);

    auto* headerSeparator = new NauFrame(this);
    headerSeparator->setFixedHeight(1);
    headerSeparator->setStyleSheet(QString("background-color: %1;").arg(palette.brush(NauPalette::Role::BackgroundHeader).color().name()));
    rootLayout->addWidget(headerSeparator);

    // ---- Chat area ----
    m_chatArea = new NauScrollWidgetVertical(this);
    m_chatArea->setFrameShape(QFrame::NoFrame);
    // Override the global QWidget background (#1B1B1B) so structural containers,
    // rows and labels are transparent; only bubbles/code-blocks set their own bg.
    m_chatArea->setStyleSheet(QStringLiteral("QWidget { background-color: transparent; }"));
    if (auto* layout = m_chatArea->layout()) {
        layout->setSpacing(messageSpacing);
        layout->setContentsMargins(10, 14, 10, 14);
    }

    // Stack: chat (page 0) + guide overlay (page 1) so the guide can be shown
    // without clearing the conversation.
    m_chatStack = new QStackedWidget(this);
    m_chatStack->setStyleSheet(QStringLiteral("QWidget { background-color: transparent; }"));
    m_chatStack->addWidget(m_chatArea);
    m_guidePage = new QWidget(m_chatStack);
    m_guidePage->setStyleSheet(QStringLiteral("background: transparent;"));
    m_chatStack->addWidget(m_guidePage);
    rootLayout->addWidget(m_chatStack, 1);

    // ---- Confirm card ----
    m_confirmCard = new NauFrame(this);
    auto* confirmLayout = new NauLayoutHorizontal(m_confirmCard);
    confirmLayout->setContentsMargins(10, 8, 10, 8);
    confirmLayout->setSpacing(10);

    auto* confirmIcon = new NauLabel(QStringLiteral("\u270E"), m_confirmCard);
    confirmIcon->setStyleSheet(QString("color: %1; font-size: 15px;").arg(theme.colorAccent().name()));
    confirmLayout->addWidget(confirmIcon, 0, Qt::AlignTop);

    m_confirmLabel = new NauLabel(QString(), m_confirmCard);
    m_confirmLabel->setWordWrap(true);
    m_confirmLabel->setFont(theme.fontStaticTextBase());
    confirmLayout->addWidget(m_confirmLabel, 1);

    m_rejectAllButton = new NauSecondaryButton(m_confirmCard);
    m_rejectAllButton->setText(tr("Reject all"));
    confirmLayout->addWidget(m_rejectAllButton);

    m_rejectButton = new NauSecondaryButton(m_confirmCard);
    m_rejectButton->setText(tr("Reject"));
    confirmLayout->addWidget(m_rejectButton);

    m_acceptButton = new NauPrimaryButton(m_confirmCard);
    m_acceptButton->setText(tr("Accept"));
    confirmLayout->addWidget(m_acceptButton);

    rootLayout->addWidget(m_confirmCard);
    m_confirmCard->hide();

    // ---- ask_user question card ----
    const QColor warnColor(224, 160, 48);
    m_questionCard = new NauFrame(this);
    // Selector by object name: a selector-less rule would cascade the border
    // onto every child widget (labels, fields, chips), painting nested frames.
    m_questionCard->setObjectName(QStringLiteral("aiQuestionCard"));
    m_questionCard->setStyleSheet(QString("QFrame#aiQuestionCard { background-color: rgba(224, 160, 48, 26); border: 1px solid %1; border-radius: 8px; }").arg(warnColor.name()));
    auto* questionLayout = new NauLayoutVertical(m_questionCard);
    questionLayout->setContentsMargins(10, 8, 10, 8);
    questionLayout->setSpacing(8);

    auto* questionHeader = new QWidget(m_questionCard);
    questionHeader->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* questionHeaderLayout = new QHBoxLayout(questionHeader);
    questionHeaderLayout->setContentsMargins(0, 0, 0, 0);
    questionHeaderLayout->setSpacing(8);
    auto* questionIcon = new QLabel(QStringLiteral("?"), questionHeader);
    questionIcon->setStyleSheet(QString("background: transparent; color: %1; font-weight: bold;").arg(warnColor.name()));
    questionHeaderLayout->addWidget(questionIcon);
    auto* questionTitle = new NauLabel(tr("ASSISTANT ASKS"), questionHeader);
    questionTitle->setStyleSheet(QString("background: transparent; color: %1; font-size: 11px; letter-spacing: 0.3px;").arg(palette.color(NauPalette::Role::Foreground).name()));
    questionHeaderLayout->addWidget(questionTitle);
    questionHeaderLayout->addStretch(1);
    questionLayout->addWidget(questionHeader);

    m_questionRowsContainer = new QWidget(m_questionCard);
    m_questionRowsContainer->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* questionRowsLayout = new QVBoxLayout(m_questionRowsContainer);
    questionRowsLayout->setContentsMargins(0, 0, 0, 0);
    questionRowsLayout->setSpacing(6);
    questionLayout->addWidget(m_questionRowsContainer);

    auto* questionButtons = new NauLayoutHorizontal;
    questionButtons->setSpacing(8);
    m_questionSkipButton = new NauSecondaryButton(m_questionCard);
    m_questionSkipButton->setText(tr("Skip"));
    m_questionAnswerButton = new NauPrimaryButton(m_questionCard);
    m_questionAnswerButton->setText(tr("Answer"));
    questionButtons->addStretch(1);
    questionButtons->addWidget(m_questionSkipButton);
    questionButtons->addWidget(m_questionAnswerButton);
    questionLayout->addLayout(questionButtons);

    rootLayout->addWidget(m_questionCard);
    m_questionCard->hide();

    // ---- Input ----
    auto* inputSeparator = new NauFrame(this);
    inputSeparator->setFixedHeight(1);
    inputSeparator->setStyleSheet(QString("background-color: %1;").arg(palette.brush(NauPalette::Role::BackgroundHeader).color().name()));
    rootLayout->addWidget(inputSeparator);

    m_footerWidget = new QWidget(this);
    m_footerWidget->setStyleSheet(QStringLiteral("background: transparent;"));

    auto* inputRow = new NauLayoutHorizontal;
    inputRow->setContentsMargins(10, 8, 10, 8);
    inputRow->setSpacing(8);

    m_input = new NauLineEdit(this);
    m_input->setPlaceholderText(tr("Ask the assistant..."));
    m_input->setFixedHeight(36);
    inputRow->addWidget(m_input, 1);

    m_sendButton = new QPushButton(this);
    m_sendButton->setIcon(theme.iconSendPrimaryStyle());
    m_sendButton->setIconSize(QSize(16, 16));
    m_sendButton->setToolTip(tr("Send"));
    m_sendButton->setFixedSize(30, 30);
    m_sendButton->setCursor(Qt::PointingHandCursor);
    m_sendButton->setStyleSheet(QString("QPushButton { background-color: %1; border: none; border-radius: 6px; }")
        .arg(theme.colorAccent().name()));
    inputRow->addWidget(m_sendButton, 0, Qt::AlignVCenter);

    m_footerWidget->setLayout(inputRow);
    rootLayout->addWidget(m_footerWidget);

    auto* hintSeparator = new NauFrame(this);
    hintSeparator->setFixedHeight(1);
    hintSeparator->setStyleSheet(QString("background-color: %1;").arg(palette.brush(NauPalette::Role::BackgroundHeader).color().name()));
    rootLayout->addWidget(hintSeparator);

    auto* hintLabel = new NauLabel(
        QStringLiteral("Enter \u2014 %1 \u00b7 /help \u2014 %2 \u00b7 /profile \u2014 %3 \u00b7 /clear \u2014 %4")
            .arg(tr("send"), tr("commands"), tr("switch profile"), tr("clear context")), this);
    hintLabel->setContentsMargins(10, 4, 10, 5);
    hintLabel->setFont(theme.fontStaticTextBase());
    hintLabel->setStyleSheet(QString("color: %1;").arg(palette.color(NauPalette::Role::Foreground).name()));
    rootLayout->addWidget(hintLabel);

    connect(m_sendButton, &QPushButton::clicked, this, [this]() {
        if (m_streaming) {
            handleStop();
        } else {
            handleSend();
        }
    });
    connect(m_settingsButton, &NauToolButton::clicked, this, &NauAIAssistantPanel::openSettings);
    connect(m_helpButton, &NauToolButton::clicked, this, [this]() {
        if (m_guideShown) {
            closeGuide();
        } else {
            showGuide();
        }
    });
    connect(m_input, &NauLineEdit::returnPressed, this, &NauAIAssistantPanel::handleSend);
    connect(m_profilePill, &NauToolButton::clicked, this, &NauAIAssistantPanel::showProfileMenu);
    connect(m_qualityPill, &NauToolButton::clicked, this, &NauAIAssistantPanel::showQualityMenu);
    connect(m_acceptButton, &NauPrimaryButton::clicked, this, [this]() {
        // Hide first: resolving may synchronously raise the next confirmation.
        hideConfirmCard();
        if (m_session) {
            m_session->resolveConfirmation(true);
        }
    });
    connect(m_rejectButton, &NauSecondaryButton::clicked, this, [this]() {
        hideConfirmCard();
        if (m_session) {
            m_session->resolveConfirmation(false);
        }
    });
    connect(m_rejectAllButton, &NauSecondaryButton::clicked, this, [this]() {
        m_autoRejectAll = true;
        hideConfirmCard();
        if (m_session) {
            m_session->resolveConfirmation(false);
        }
    });
    connect(m_questionAnswerButton, &NauPrimaryButton::clicked, this, [this]() {
        QStringList answers;
        for (NauLineEdit* field : m_questionAnswers) {
            answers << (field != nullptr ? field->text() : QString());
        }
        hideQuestionCard();
        if (m_session) {
            m_session->resolveQuestion(answers);
        }
    });
    connect(m_questionSkipButton, &NauSecondaryButton::clicked, this, [this]() {
        hideQuestionCard();
        if (m_session) {
            m_session->resolveQuestion({});
        }
    });

    refreshProfileUi();
    refreshQualityUi();
    applyTheme();
    setStatus(Status::Ready);
    showHelpNote();
}

void NauAIAssistantPanel::buildSession()
{
    m_toolRegistry = std::make_shared<ToolRegistry>();
    Nau::AiTools::registerAllTools(*m_toolRegistry, m_projectRoot, m_mainEditor);

    // Screenshot tool needs the editor interface (viewport access).
    Nau::AiTools::registerScreenshotViewportTool(*m_toolRegistry, m_mainEditor);

    // Build controller + the build_project tool (full dev cycle: edit -> build).
    if (NauEditorInterface::currentProject() != nullptr) {
        m_buildController = std::make_unique<NauBuildController>(*NauEditorInterface::currentProject(), this);
        Nau::AiTools::registerBuildProjectTool(*m_toolRegistry, m_buildController.get());
        connect(m_buildController.get(), &NauBuildController::eventBuildStarted, this, [this]() {
            appendSystemNote(tr("Build started."));
        });
        connect(m_buildController.get(), &NauBuildController::eventBuildProgress, this, [this](const QString& message) {
            appendSystemNote(tr("Build: %1").arg(message));
        });
        connect(m_buildController.get(), &NauBuildController::eventBuildFinished, this, [this](bool success) {
            appendSystemNote(success ? tr("Build finished successfully.") : tr("Build failed. Check the build log."));
            // Drive the dev loop: the agent reviews the log and fixes errors itself.
            if (m_session != nullptr && !m_session->isBusy()) {
                const QString directive = success
                    ? tr("[Build finished successfully] Summarize the build result briefly for the user.")
                    : tr("[Build FAILED] Read get_build_log, find the errors, fix them in the code "
                         "and rebuild until the build succeeds. Report what was broken and how you fixed it.");
                m_session->sendUserMessage(directive.toStdString());
            }
        });
    }

    auto backend = std::make_unique<OpenAiCompatibleBackend>(AgentBackendConfig{});
    m_session = std::make_unique<AgentSession>(std::move(backend), m_toolRegistry, this);

    syncBackendConfig();
    {
        const QString language = NauSettings::editorLanguage();
        m_session->setEditorLanguage(language.toStdString());
    }

    if (!m_projectRoot.empty()) {
        const QString sessionsDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/ai_sessions";
        QDir().mkpath(sessionsDir);
        const QByteArray hash = QCryptographicHash::hash(QByteArray::fromStdString(m_projectRoot), QCryptographicHash::Sha1).toHex().left(16);
        const QString sessionPath = sessionsDir + "/" + QString::fromLatin1(hash) + ".json";
        m_session->setPersistencePath(sessionPath.toStdString());
        renderHistory();

        // First launch / empty history: show the onboarding guide.
        if (m_session->history().size() <= 1) {
            renderGuide();
        }
    }

    connect(m_session.get(), &AgentSession::eventTurnStarted, this, [this]() {
        m_streaming = true;
        m_streamRaw.clear();
        m_autoRejectAll = false;
        setStatus(Status::Streaming);
        createAssistantSegment();
    });

    connect(m_session.get(), &AgentSession::eventStreamDelta, this, [this](const QString& delta) {
        // A tool result was added between two streaming chunks: start a fresh
        // segment below the tool card so the interleaving reads naturally.
        if (m_currentAssistantView == nullptr) {
            createAssistantSegment();
        }
        m_streamRaw += delta;
        m_currentAssistantView->setText(m_streamRaw);
        scrollToBottom();
    });

    connect(m_session.get(), &AgentSession::eventTurnFinished, this, [this](const QString&) {
        m_streaming = false;
        m_autoRejectAll = false;
        setStatus(Status::Ready);
        finalizeCurrentSegment();
    });

    connect(m_session.get(), &AgentSession::eventError, this, [this](const QString& message) {
        m_streaming = false;
        m_autoRejectAll = false;
        setStatus(Status::Error);
        if (!m_streamRaw.isEmpty()) {
            appendAssistantMessage(m_streamRaw);
            m_streamRaw.clear();
        }
        appendSystemNote(tr("Error: %1").arg(message));
        m_currentAssistantView = nullptr;
        m_currentAssistantContainer = nullptr;
    });

    connect(m_session.get(), &AgentSession::eventToolResultAdded, this, [this](const QString& toolName, const QString& summary, const QString& details) {
        // Flush the streamed text so the tool card and the following text keep
        // their natural order.
        finalizeCurrentSegment();
        appendToolResult(toolName, summary, details);
    });

    connect(m_session.get(), &AgentSession::eventConfirmRequested, this, [this](const QString& toolName, const QString& argumentsJson) {
        showConfirmCard(toolName, argumentsJson);
    });

    connect(m_session.get(), &AgentSession::eventQuestionRequested, this, [this](const QString& questionsJson) {
        showQuestionCard(questionsJson);
    });

    connect(m_session.get(), &AgentSession::eventContextCompacted, this, [this](const QString& info) {
        appendSystemNote(info);
    });
}

void NauAIAssistantPanel::handleSend()
{
    const QString text = m_input->text().trimmed();
    if (text.isEmpty() || m_session == nullptr || m_streaming) {
        return;
    }

    m_input->clear();

    if (handleSlashCommand(text)) {
        return;
    }

    // Dismiss the onboarding guide when the first real message is sent.
    if (m_guideShown) {
        m_chatStack->setCurrentWidget(m_chatArea);
        m_guideShown = false;
    }

    appendUserMessage(text);
    m_session->sendUserMessage(text.toStdString());
}

void NauAIAssistantPanel::handleStop()
{
    if (m_session != nullptr) {
        m_session->cancel();
    }
}

void NauAIAssistantPanel::openSettings()
{
    NauAIAssistantSettingsDialog dialog(this);
    if (dialog.showModal() == NauDialog::Accepted) {
        refreshProfileUi();
        syncBackendConfig();
        // Re-render the onboarding checklist so checkboxes reflect the changes
        // immediately (no restart required).
        if (m_guideShown) {
            showGuide();
        }
    }
}

void NauAIAssistantPanel::syncBackendConfig()
{
    if (m_session == nullptr) {
        return;
    }

    const AiProfile profile = AiAssistantSettingsStorage::activeProfile();
    const QString apiKey = AiAssistantSettingsStorage::apiKeyFor(profile.id);

    AgentBackendConfig backendConfig;
    backendConfig.baseUrl = profile.baseUrl.toStdString();
    backendConfig.apiKey = apiKey.toStdString();
    backendConfig.model = profile.model.toStdString();
    backendConfig.temperature = qualityTemperature(profile.quality);

    m_session->setBackendConfig(backendConfig);
    m_session->setTokenLimit(static_cast<size_t>(AiAssistantSettingsStorage::tokenLimit()));
}

void NauAIAssistantPanel::refreshProfileUi()
{
    const AiProfile profile = AiAssistantSettingsStorage::activeProfile();
    m_profilePill->setText(QStringLiteral("%1 \u00b7 %2 \u25be").arg(profile.name, profile.model));

    auto& theme = Nau::Theme::current();
    const QColor accent = theme.colorAccent();
    const int pillRadius = theme.styleAssistantPill().styleByState[NauWidgetState::Active].radiusSize.width();
    m_profilePill->setStyleSheet(QString(
        "QToolButton { background-color: %1; border: 1px solid %2; border-radius: %3px; padding: 3px 9px; color: %4; }")
        .arg(withAlpha(accent, 36), withAlpha(accent, 120), QString::number(pillRadius), theme.paletteLogger().color(NauPalette::Role::ForegroundBrightText).name()));
}

void NauAIAssistantPanel::refreshQualityUi()
{
    const AiProfile profile = AiAssistantSettingsStorage::activeProfile();
    m_qualityPill->setText(QStringLiteral("%1 \u25be").arg(tr(qualityNames[clampQuality(profile.quality)])));

    const NauPalette palette = Nau::Theme::current().paletteLogger();
    const int pillRadius = Nau::Theme::current().styleAssistantPill().styleByState[NauWidgetState::Active].radiusSize.width();
    m_qualityPill->setStyleSheet(QString(
        "QToolButton { background-color: %1; border: 1px solid %2; border-radius: %3px; padding: 3px 9px; color: %4; }")
        .arg(palette.brush(NauPalette::Role::BackgroundHeader).color().name(),
             palette.brush(NauPalette::Role::BackgroundHeader).color().name(),
             QString::number(pillRadius),
             palette.color(NauPalette::Role::ForegroundBrightText).name()));
}

void NauAIAssistantPanel::showProfileMenu()
{
    const QVector<AiProfile> profiles = AiAssistantSettingsStorage::profiles();
    const QString activeId = AiAssistantSettingsStorage::activeProfile().id;

    QMenu menu(this);
    for (const auto& profile : profiles) {
        QAction* action = menu.addAction(QStringLiteral("%1 \u00b7 %2").arg(profile.name, profile.model));
        action->setCheckable(true);
        action->setChecked(profile.id == activeId);
        connect(action, &QAction::triggered, this, [this, id = profile.id]() {
            AiAssistantSettingsStorage::setActiveProfile(id);
            refreshProfileUi();
            syncBackendConfig();
        });
    }
    menu.addSeparator();
    QAction* settingsAction = menu.addAction(tr("Configure profiles..."));
    connect(settingsAction, &QAction::triggered, this, &NauAIAssistantPanel::openSettings);

    menu.exec(m_profilePill->mapToGlobal(QPoint(0, m_profilePill->height())));
}

void NauAIAssistantPanel::showQualityMenu()
{
    const int current = clampQuality(AiAssistantSettingsStorage::activeProfile().quality);

    QMenu menu(this);
    for (int i = 0; i < qualityCount; ++i) {
        QAction* action = menu.addAction(tr(qualityNames[i]));
        action->setCheckable(true);
        action->setChecked(i == current);
        connect(action, &QAction::triggered, this, [this, i]() {
            AiProfile profile = AiAssistantSettingsStorage::activeProfile();
            profile.quality = i;
            AiAssistantSettingsStorage::saveProfile(profile);
            refreshQualityUi();
            syncBackendConfig();
        });
    }

    menu.exec(m_qualityPill->mapToGlobal(QPoint(0, m_qualityPill->height())));
}

bool NauAIAssistantPanel::handleSlashCommand(const QString& text)
{
    if (!text.startsWith('/')) {
        return false;
    }

    const int spaceIndex = text.indexOf(' ');
    const QString command = (spaceIndex < 0 ? text : text.left(spaceIndex)).toLower();
    const QString argument = spaceIndex < 0 ? QString() : text.mid(spaceIndex + 1).trimmed();

    if (command == "/help") {
        showHelpNote();
        return true;
    }

    if (command == "/guide") {
        showGuide();
        return true;
    }

    if (command == "/clear") {
        if (m_session != nullptr) {
            m_session->resetHistory();
        }
        m_streaming = false;
        setStatus(Status::Ready);
        m_streamRaw.clear();
        // Clear the conversation. Do not reopen the onboarding guide here.
        clearChat();
        return true;
    }

    if (command == "/profile") {
        if (argument.isEmpty()) {
            const AiProfile profile = AiAssistantSettingsStorage::activeProfile();
            appendSystemNote(tr("Active profile: %1 \u00b7 %2").arg(profile.name, profile.model));
            return true;
        }
        if (argument.compare("list", Qt::CaseInsensitive) == 0) {
            const auto profiles = AiAssistantSettingsStorage::profiles();
            QStringList names;
            for (const auto& profile : profiles) {
                names << profile.name;
            }
            appendSystemNote(tr("Profiles: %1").arg(names.join(", ")));
            return true;
        }
        const auto profiles = AiAssistantSettingsStorage::profiles();
        for (const auto& profile : profiles) {
            if (profile.name.compare(argument, Qt::CaseInsensitive) == 0) {
                AiAssistantSettingsStorage::setActiveProfile(profile.id);
                refreshProfileUi();
                syncBackendConfig();
                appendSystemNote(tr("Profile switched to: %1").arg(profile.name));
                return true;
            }
        }
        appendSystemNote(tr("Profile \"%1\" not found. Use /profile list.").arg(argument));
        return true;
    }

    if (command == "/model") {
        AiProfile profile = AiAssistantSettingsStorage::activeProfile();
        if (argument.isEmpty()) {
            appendSystemNote(tr("Model: %1").arg(profile.model));
        } else {
            profile.model = argument;
            AiAssistantSettingsStorage::saveProfile(profile);
            refreshProfileUi();
            syncBackendConfig();
            appendSystemNote(tr("Model changed to: %1").arg(argument));
        }
        return true;
    }

    if (command == "/quality") {
        AiProfile profile = AiAssistantSettingsStorage::activeProfile();
        if (argument.isEmpty()) {
            appendSystemNote(tr("Quality: %1").arg(tr(qualityNames[clampQuality(profile.quality)])));
            return true;
        }
        for (int i = 0; i < qualityCount; ++i) {
            if (argument.compare(QLatin1String(qualityNames[i]), Qt::CaseInsensitive) == 0) {
                profile.quality = i;
                AiAssistantSettingsStorage::saveProfile(profile);
                refreshQualityUi();
                syncBackendConfig();
                appendSystemNote(tr("Quality changed to: %1").arg(tr(qualityNames[i])));
                return true;
            }
        }
        appendSystemNote(tr("Unknown quality \"%1\". Available: Fast, Balanced, Creative.").arg(argument));
        return true;
    }

    if (command == "/settings") {
        openSettings();
        return true;
    }

    appendSystemNote(tr("Unknown command \"%1\". Type /help.").arg(command));
    return true;
}

void NauAIAssistantPanel::showHelpNote()
{
    appendSystemNote(tr(
        "/help \u2014 commands \u00b7 /clear \u2014 clear \u00b7 /profile [name|list] \u2014 profile \u00b7 "
        "/model <name> \u2014 model \u00b7 /quality <Fast|Balanced|Creative> \u00b7 /settings"));
}

void NauAIAssistantPanel::appendUserMessage(const QString& text)
{
    auto* row = new QWidget(m_chatArea);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(0);

    row->setStyleSheet(QStringLiteral("background: transparent; border: none;"));

    auto* container = new QWidget(row);
    // Explicitly transparent: the global editor stylesheet paints every QWidget
    // with a solid background, which would show as a second plate behind the bubble.
    container->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    auto* containerLayout = new QVBoxLayout(container);
    containerLayout->setContentsMargins(0, 0, 0, 0);
    containerLayout->setSpacing(3);

    const NauPalette palette = Nau::Theme::current().paletteLogger();

    auto* who = new NauLabel(tr("You"), container);
    QFont whoFont = Nau::Theme::current().fontStaticTextBase();
    whoFont.setPixelSize(11);
    who->setFont(whoFont);
    who->setStyleSheet(QString("background: transparent; color: %1;").arg(palette.color(NauPalette::Role::Foreground).name()));
    containerLayout->addWidget(who, 0, Qt::AlignLeft);

    auto* bubble = new NauChatBubble(container);
    // Opaque pre-blended colors: see blendOver above.
    bubble->setAttribute(Qt::WA_StyledBackground, false);
    auto* bubbleLayout = new QVBoxLayout(bubble);
    bubbleLayout->setContentsMargins(12, 8, 12, 8);
    bubbleLayout->setSpacing(0);
    auto* label = new NauLabel(text, bubble);
    // Default size policy: with wordWrap the QLabel size hint is unreliable when
    // constrained to Maximum and the bubble would squeeze to a word per line.
    label->setWordWrap(true);
    label->setStyleSheet(QString("background: transparent; border: none; color: %1;").arg(palette.color(NauPalette::Role::ForegroundBrightText).name()));
    bubbleLayout->addWidget(label);

    const QColor accent = Nau::Theme::current().colorAccent();
    // Base tone close to the approved mockup bubble (#252840 over a dark panel):
    // the logger palette background (0x282828) is lighter and pushes the blend
    // too violet, the inspector palette (0x1C1C1C) matches the design tone.
    const QColor chatBackground = Nau::Theme::current().paletteObjectInspector().brush(NauPalette::Role::Background).color();
    bubble->setColors(blendOver(chatBackground, accent, 36), blendOver(chatBackground, accent, 89));
    containerLayout->addWidget(bubble);

    rowLayout->addWidget(container, 1);
    // User messages span the full chat width (zero side indent), wrapping only
    // at the row edge; the square bottom-right corner stays.
    m_messageContainers.push_back({container, 0.0});
    applyChatIndent(container, 0.0, true);
    addChatWidget(row);
    scrollToBottom();
}

void NauAIAssistantPanel::appendAssistantMessage(const QString& markdown)
{
    if (markdown.trimmed().isEmpty()) {
        return;
    }

    auto* row = new QWidget(m_chatArea);
    row->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(0);

    auto* container = new QWidget(row);
    container->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* containerLayout = new QVBoxLayout(container);
    containerLayout->setContentsMargins(0, 0, 0, 0);
    containerLayout->setSpacing(2);

    auto* who = new NauLabel(QStringLiteral("%1 \u00b7 %2").arg(tr("Assistant"), QString::fromStdString(AiAssistantSettingsStorage::activeProfile().model.toStdString())), container);
    who->setStyleSheet(QString("background: transparent; color: %1;").arg(Nau::Theme::current().colorAccent().name()));
    containerLayout->addWidget(who);

    renderAssistantSegments(containerLayout, markdown);

    rowLayout->addWidget(container, 1);
    // Negative marker: assistant messages are indented from the right.
    m_messageContainers.push_back({container, -messageIndentFraction});
    applyChatIndent(container, messageIndentFraction, false);
    addChatWidget(row);
    scrollToBottom();
}

void NauAIAssistantPanel::addChatWidget(QWidget* widget)
{
    if (auto* layout = qobject_cast<QBoxLayout*>(m_chatArea->layout())) {
        // Insert before the trailing stretch so messages keep chronological order.
        layout->insertWidget(layout->count() - 1, widget);
    }
}

void NauAIAssistantPanel::renderAssistantSegments(QVBoxLayout* layout, const QString& markdown)
{
    const QVector<MarkdownSegment> segments = splitMarkdown(markdown);
    for (const auto& segment : segments) {
        if (segment.isCode) {
            QWidget* block = createCodeBlock(layout->parentWidget(), segment.language, segment.text);
            layout->addWidget(block);
            if (auto* body = block->findChild<QTextBrowser*>()) {
                m_codeBlockBodies.push_back(body);
                QTimer::singleShot(0, this, [this]() { updateCodeBlockHeights(); });
            }
        } else {
            auto* label = new QLabel(segment.text, layout->parentWidget());
            label->setTextFormat(Qt::MarkdownText);
            label->setWordWrap(true);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse);
            label->setStyleSheet(QString("background: transparent; color: %1;").arg(Nau::Theme::current().paletteLogger().color(NauPalette::Role::ForegroundBrightText).name()));
            layout->addWidget(label);
        }
    }
}

void NauAIAssistantPanel::updateCodeBlockHeights()
{
    for (QTextBrowser* body : m_codeBlockBodies) {
        if (body == nullptr) {
            continue;
        }
        const int docH = int(body->document()->size().height());
        const int sbH = body->horizontalScrollBar()->isVisible() ? body->horizontalScrollBar()->height() : 0;
        body->setFixedHeight(docH + sbH + 4);
    }
}

void NauAIAssistantPanel::appendToolResult(const QString& toolName, const QString& summaryText, const QString& details)
{
    auto* row = new QWidget(m_chatArea);
    row->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto* rowLayout = new QVBoxLayout(row);
    rowLayout->setContentsMargins(2, 0, 2, 0);
    rowLayout->setSpacing(2);

    auto* headerRow = new QWidget(row);
    headerRow->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto* headerLayout = new QHBoxLayout(headerRow);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(6);

    auto* check = new NauLabel(QStringLiteral("\u2713"), headerRow);
    check->setStyleSheet(QString("background: transparent; color: %1;").arg(Nau::Theme::current().colorSuccess().name()));
    headerLayout->addWidget(check);

    auto* name = new NauLabel(toolName, headerRow);
    name->setStyleSheet(QString("background: transparent; font-family: Consolas, monospace; color: %1;").arg(Nau::Theme::current().paletteLogger().color(NauPalette::Role::ForegroundBrightText).name()));
    headerLayout->addWidget(name);

    auto* summary = new NauLabel(summaryText, headerRow);
    summary->setStyleSheet(QString("background: transparent; color: %1;").arg(Nau::Theme::current().paletteLogger().color(NauPalette::Role::Foreground).name()));
    headerLayout->addWidget(summary, 1);

    headerLayout->addStretch(1);

    auto* expandButton = new NauToolButton(headerRow);
    expandButton->setIcon(Nau::Theme::current().iconArrowDown());
    expandButton->setCheckable(true);
    expandButton->setToolTip(tr("Expand / collapse"));
    headerLayout->addWidget(expandButton);

    rowLayout->addWidget(headerRow);

    auto* detailsLabel = new NauLabel(details, row);
    detailsLabel->setWordWrap(true);
    detailsLabel->setStyleSheet(QString("background: transparent; color: %1;").arg(Nau::Theme::current().paletteLogger().color(NauPalette::Role::Foreground).name()));
    detailsLabel->hide();
    rowLayout->addWidget(detailsLabel);

    connect(expandButton, &NauToolButton::toggled, this, [detailsLabel](bool checked) {
        detailsLabel->setVisible(checked);
    });

    addChatWidget(row);
    scrollToBottom();
}

void NauAIAssistantPanel::createAssistantSegment()
{
    auto* row = new QWidget(m_chatArea);
    row->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(0);

    auto* container = new QWidget(row);
    container->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* containerLayout = new QVBoxLayout(container);
    containerLayout->setContentsMargins(0, 0, 0, 0);
    containerLayout->setSpacing(2);

    auto* who = new NauLabel(QStringLiteral("%1 \u00b7 %2").arg(tr("Assistant"), QString::fromStdString(AiAssistantSettingsStorage::activeProfile().model.toStdString())), container);
    who->setStyleSheet(QString("background: transparent; color: %1;").arg(Nau::Theme::current().colorAccent().name()));
    containerLayout->addWidget(who);

    auto* body = new QLabel(container);
    body->setTextFormat(Qt::PlainText);
    body->setWordWrap(true);
    body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    body->setStyleSheet(QStringLiteral("background: transparent;"));
    containerLayout->addWidget(body);

    rowLayout->addWidget(container, 1);

    m_currentAssistantContainer = container;
    m_currentAssistantView = body;
    // Negative marker: assistant messages are indented from the right.
    m_messageContainers.push_back({container, -messageIndentFraction});
    applyChatIndent(container, messageIndentFraction, false);
    addChatWidget(row);
    scrollToBottom();
}

void NauAIAssistantPanel::finalizeCurrentSegment()
{
    if (m_currentAssistantView != nullptr && m_currentAssistantContainer != nullptr) {
        if (auto* layout = qobject_cast<QVBoxLayout*>(m_currentAssistantContainer->layout())) {
            layout->removeWidget(m_currentAssistantView);
            delete m_currentAssistantView;
            renderAssistantSegments(layout, m_streamRaw);
        }
    }
    m_streamRaw.clear();
    m_currentAssistantView = nullptr;
    m_currentAssistantContainer = nullptr;
}

void NauAIAssistantPanel::appendSystemNote(const QString& text)
{
    auto* label = new NauLabel(text, m_chatArea);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignCenter);
    label->setStyleSheet(QString("background: transparent; color: %1; font-style: italic;").arg(Nau::Theme::current().paletteLogger().color(NauPalette::Role::Foreground).name()));
    addChatWidget(label);
    scrollToBottom();
}

void NauAIAssistantPanel::renderHistory()
{
    if (m_session == nullptr) {
        return;
    }

    for (const auto& message : m_session->history()) {
        switch (message.role) {
            case AgentMessage::Role::System:
                break;
            case AgentMessage::Role::User:
                appendUserMessage(QString::fromStdString(message.content));
                break;
            case AgentMessage::Role::Assistant:
                appendAssistantMessage(QString::fromStdString(message.content));
                break;
            case AgentMessage::Role::Tool:
                appendToolResult(QString::fromStdString(message.toolName),
                                 QString::fromStdString(message.summary),
                                 QString::fromStdString(message.content));
                break;
        }
    }
}

void NauAIAssistantPanel::applyChatIndent(QWidget* container, double indentFraction, bool isUserMessage)
{
    if (container == nullptr || container->parentWidget() == nullptr) {
        return;
    }
    auto* rowLayout = qobject_cast<QBoxLayout*>(container->parentWidget()->layout());
    if (rowLayout == nullptr) {
        return;
    }
    const int indent = int(chatWidth() * indentFraction);
    rowLayout->setContentsMargins(isUserMessage ? indent : 0, 0, isUserMessage ? 0 : indent, 0);
}

void NauAIAssistantPanel::updateMessageMaxWidths()
{
    for (auto& entry : m_messageContainers) {
        if (entry.first != nullptr) {
            // Sign encodes the side: positive/zero - left indent (user),
            // negative - right indent (assistant).
            applyChatIndent(entry.first, std::abs(entry.second), entry.second >= 0.0);
        }
    }
}

void NauAIAssistantPanel::showConfirmCard(const QString& toolName, const QString& argumentsJson)
{
    if (m_autoRejectAll) {
        if (m_session) {
            m_session->resolveConfirmation(false);
        }
        return;
    }

    QString description = tr("Run action \"%1\"").arg(toolName);
    const QJsonDocument doc = QJsonDocument::fromJson(argumentsJson.toUtf8());
    if (doc.isObject()) {
        const QJsonObject args = doc.object();
        const QString path = args.value("path").toString();
        const QString content = args.value("content").toString();
        if (toolName == QLatin1String("write_project_file") && !path.isEmpty()) {
            const QString absolutePath = m_projectRoot.empty()
                ? path
                : QDir(QString::fromStdString(m_projectRoot)).filePath(path);
            const bool exists = QFileInfo::exists(absolutePath);
            const QString kind = exists ? tr("overwrite") : tr("new file");
            description = tr("The assistant wants to <b>write the file</b> \"%1\" (%2 bytes, %3)")
                .arg(path).arg(content.toUtf8().size()).arg(kind);
        }
    }
    m_confirmLabel->setText(description);
    m_confirmCard->show();
}

void NauAIAssistantPanel::hideConfirmCard()
{
    m_confirmCard->hide();
}

void NauAIAssistantPanel::showQuestionCard(const QString& questionsJson)
{
    m_pendingQuestionJson = questionsJson;
    m_questionAnswers.clear();

    // Clear previous rows.
    if (auto* rowsLayout = m_questionRowsContainer->layout()) {
        while (QLayoutItem* item = rowsLayout->takeAt(0)) {
            if (QWidget* widget = item->widget()) {
                delete widget;
            }
            delete item;
        }
    }

    const QJsonDocument doc = QJsonDocument::fromJson(questionsJson.toUtf8());
    const QJsonArray questions = doc.isObject() ? doc.object().value("questions").toArray() : QJsonArray();
    if (doc.isObject() && !questions.isEmpty()) {
        auto* rowsLayout = m_questionRowsContainer->layout();
        for (const auto& q : questions) {
            const QString questionText = q.toObject().value("question").toString();
            const QJsonArray options = q.toObject().value("options").toArray();

            auto* questionLabel = new QLabel(questionText, m_questionRowsContainer);
            questionLabel->setWordWrap(true);
            questionLabel->setStyleSheet(QString("background: transparent; border: none; color: %1;").arg(Nau::Theme::current().paletteLogger().color(NauPalette::Role::ForegroundBrightText).name()));
            rowsLayout->addWidget(questionLabel);

            auto* answerField = new NauLineEdit(m_questionRowsContainer);

            if (!options.isEmpty()) {
                auto* chipsRow = new QWidget(m_questionRowsContainer);
                chipsRow->setStyleSheet(QStringLiteral("background: transparent;"));
                auto* chipsLayout = new QHBoxLayout(chipsRow);
                chipsLayout->setContentsMargins(0, 0, 0, 0);
                chipsLayout->setSpacing(4);

                auto* group = new QButtonGroup(chipsRow);
                group->setExclusive(true);

                const NauPalette chipPalette = Nau::Theme::current().paletteLogger();
                const QString chipBright = chipPalette.color(NauPalette::Role::ForegroundBrightText).name();
                const QString chipRaised = chipPalette.brush(NauPalette::Role::BackgroundHeader).color().name();
                const QString chipBorder = chipPalette.brush(NauPalette::Role::BackgroundHeader).color().name();
                const QString chipAccent = Nau::Theme::current().colorAccent().name();
                const QString chipSoft = QStringLiteral("rgba(65, 84, 255, 36)");

                for (const auto& option : options) {
                    auto* chip = new QPushButton(option.toString(), chipsRow);
                    chip->setCheckable(true);
                    chip->setCursor(Qt::PointingHandCursor);
                    group->addButton(chip);
                    chipsLayout->addWidget(chip);

                    auto applyChipStyle = [chip, chipBright, chipRaised, chipBorder, chipAccent, chipSoft](bool selected) {
                        chip->setStyleSheet(selected
                            ? QString("QPushButton { background-color: %1; border: 1px solid %2; border-radius: 5px; padding: 4px 10px; font-size: 12px; color: %3; }").arg(chipSoft, chipAccent, chipBright)
                            : QString("QPushButton { background-color: %1; border: 1px solid %2; border-radius: 5px; padding: 4px 10px; font-size: 12px; color: %3; }").arg(chipRaised, chipBorder, chipBright));
                    };
                    connect(chip, &QPushButton::toggled, this, [applyChipStyle](bool selected) { applyChipStyle(selected); });
                    applyChipStyle(false);

                    // Capture the text, not the QJsonValueRef from the range-for:
                    // the array goes out of scope before the button is clicked.
                    const QString optionText = option.toString();
                    connect(chip, &QPushButton::clicked, this, [answerField, optionText]() {
                        answerField->setText(optionText);
                    });
                }
                chipsLayout->addStretch(1);
                rowsLayout->addWidget(chipsRow);
            }

            rowsLayout->addWidget(answerField);
            m_questionAnswers.push_back(answerField);
        }
    }

    m_questionCard->show();
    setStatus(Status::WaitingInput);
}

void NauAIAssistantPanel::hideQuestionCard()
{
    m_questionCard->hide();
}

void NauAIAssistantPanel::showGuide()
{
    // Clear the previous guide page content.
    if (auto* pageLayout = m_guidePage->layout()) {
        while (QLayoutItem* item = pageLayout->takeAt(0)) {
            if (QWidget* widget = item->widget()) {
                delete widget;
            }
            delete item;
        }
        delete pageLayout;
    }

    auto* pageLayout = new QVBoxLayout(m_guidePage);
    pageLayout->setContentsMargins(0, 0, 0, 0);

    // Wrap the guide in a scroll area so it fits on a 1080p screen without
    // hiding the header.
    auto* scroll = new QScrollArea(m_guidePage);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    scroll->setWidget(buildGuideContent(scroll, [this]() {
        closeGuide();
    }));
    pageLayout->addWidget(scroll);

    // While the guide overlays the chat, hide the input footer and mark the help
    // button as active so it is clear where the chat went.
    if (m_footerWidget != nullptr) {
        m_footerWidget->hide();
    }
    if (m_helpButton != nullptr) {
        m_helpButton->setCheckable(true);
        m_helpButton->setChecked(true);
    }

    m_chatStack->setCurrentWidget(m_guidePage);
    m_guideShown = true;
}

void NauAIAssistantPanel::closeGuide()
{
    m_chatStack->setCurrentWidget(m_chatArea);
    m_guideShown = false;
    if (m_footerWidget != nullptr) {
        m_footerWidget->show();
    }
    if (m_helpButton != nullptr) {
        m_helpButton->setChecked(false);
    }
}

void NauAIAssistantPanel::clearChat()
{
    QLayout* layout = m_chatArea->layout();
    while (layout->count() > 1) {
        QLayoutItem* item = layout->takeAt(0);
        if (QWidget* widget = item->widget()) {
            delete widget;
        }
        delete item;
    }
    m_messageContainers.clear();
    m_codeBlockBodies.clear();
}

void NauAIAssistantPanel::renderGuide()
{
    showGuide();
}

QWidget* NauAIAssistantPanel::buildGuideContent(QWidget* parent, std::function<void()> onClose)
{
    const NauPalette palette = Nau::Theme::current().paletteLogger();
    const QString bright = palette.color(NauPalette::Role::ForegroundBrightText).name();
    const QString dim = palette.color(NauPalette::Role::Foreground).name();
    const QString faint = QStringLiteral("#5b5b5b");
    const QString accent = Nau::Theme::current().colorAccent().name();
    const QString success = Nau::Theme::current().colorSuccess().name();
    const QString raised = palette.brush(NauPalette::Role::BackgroundHeader).color().name();
    const QString border = palette.brush(NauPalette::Role::BackgroundHeader).color().name();

    auto* container = new QWidget(parent);
    container->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* v = new QVBoxLayout(container);
    v->setContentsMargins(20, 20, 20, 20);
    v->setSpacing(14);

    // Close ("back") button at the top-right.
    auto* topRow = new QWidget(container);
    topRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* topLayout = new QHBoxLayout(topRow);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->addStretch(1);
    auto* closeButton = new QPushButton(QStringLiteral("\u2715"), topRow);
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setFixedSize(24, 24);
    closeButton->setStyleSheet(QString("QPushButton { background: transparent; color: %1; border: none; font-size: 13px; }").arg(dim));
    topLayout->addWidget(closeButton);
    v->addWidget(topRow);
    connect(closeButton, &QPushButton::clicked, this, [onClose]() { onClose(); });

    // Logo.
    auto* logo = new QLabel(QStringLiteral("Nau <span style=\"color:%1\">AI Assistant</span>").arg(accent), container);
    logo->setAlignment(Qt::AlignCenter);
    logo->setTextFormat(Qt::RichText);
    logo->setStyleSheet(QString("background: transparent; color: %1; font-size: 15px; font-weight: 600;").arg(bright));
    v->addWidget(logo);

    auto* subtitle = new QLabel(tr("Game development assistant right in the editor"), container);
    subtitle->setAlignment(Qt::AlignCenter);
    subtitle->setWordWrap(true);
    subtitle->setStyleSheet(QString("background: transparent; color: %1; font-size: 12px;").arg(dim));
    v->addWidget(subtitle);

    // Setup checklist (cards).
    const QVector<AiProfile> profiles = AiAssistantSettingsStorage::profiles();
    const AiProfile active = AiAssistantSettingsStorage::activeProfile();
    const QString activeKey = AiAssistantSettingsStorage::apiKeyFor(active.id);
    const bool localProfile = active.baseUrl.contains(QStringLiteral("localhost"));
    const bool keyOk = !activeKey.isEmpty() || localProfile;
    const bool connectionOk = QSettings().value(QStringLiteral("AiAssistant/%1/connectionOk").arg(active.id), false).toBool();

    auto addStep = [&](const QString& number, const QString& text, const QString& status, bool done) {
        auto* step = new QWidget(container);
        step->setStyleSheet(QString("background-color: %1; border: 1px solid %2; border-radius: 6px;").arg(raised, border));
        auto* h = new QHBoxLayout(step);
        h->setContentsMargins(12, 8, 12, 8);
        h->setSpacing(10);
        auto* circle = new QLabel(done ? QStringLiteral("\u2713") : number, step);
        circle->setAlignment(Qt::AlignCenter);
        circle->setFixedSize(20, 20);
        circle->setStyleSheet(QString("background-color: %1; color: %2; border-radius: 10px; font-size: 11px;").arg(done ? success : border, done ? QStringLiteral("#101010") : bright));
        h->addWidget(circle);
        auto* label = new QLabel(text, step);
        label->setWordWrap(true);
        label->setStyleSheet(QString("background: transparent; color: %1; font-size: 12.5px;").arg(done ? dim : bright));
        h->addWidget(label, 1);
        auto* statusLabel = new QLabel(status, step);
        statusLabel->setStyleSheet(QString("background: transparent; color: %1; font-size: 11px;").arg(done ? success : faint));
        h->addWidget(statusLabel);
        v->addWidget(step);
    };

    addStep(QStringLiteral("1"), tr("Provider profile selected"), profiles.isEmpty() ? QStringLiteral("—") : active.name, !profiles.isEmpty());
    addStep(QStringLiteral("2"), tr("API key saved"), localProfile ? tr("not needed") : QStringLiteral("Credential Manager"), keyOk);
    addStep(QStringLiteral("3"), tr("Check the connection"), tr("in settings"), connectionOk);

    // How to connect.
    auto addSection = [&](const QString& title) {
        auto* t = new QLabel(title.toUpper(), container);
        t->setStyleSheet(QString("background: transparent; color: %1; font-size: 11px; letter-spacing: 0.4px;").arg(faint));
        v->addWidget(t);
    };
    auto addRow = [&](const QString& text) {
        auto* r = new QLabel(text, container);
        r->setWordWrap(true);
        r->setStyleSheet(QString("background: transparent; color: %1; font-size: 12px;").arg(dim));
        v->addWidget(r);
    };

    addSection(tr("How to connect a model"));
    addRow(tr("1. Open settings (the gear icon in the panel header)."));
    addRow(tr("2. Pick a profile (DeepSeek, Local Ollama) or add your own: name, base URL, model."));
    addRow(tr("3. Paste the API key - it is stored in the Windows Credential Manager, not in project files."));
    addRow(tr("4. Press \"Test connection\", then \"Save\". A local Ollama endpoint needs no key."));

    addSection(tr("Model requirements"));
    addRow(tr("Any OpenAI-compatible endpoint (POST /chat/completions) with streaming (SSE) will work."));
    addRow(tr("Tools require function calling support in the model (e.g. deepseek-chat, gpt-4o)."));
    addRow(tr("A larger context window is better for long sessions; the limit is configurable in settings."));
    addRow(tr("Local: run Ollama and point the profile at http://localhost:11434/v1 with your model name."));

    // Quick start.
    addSection(tr("Quick start"));
    const QStringList examples = {
        tr("What is selected in the scene?"),
        tr("Read config/app.json"),
        tr("Create a level config"),
    };
    const QStringList exampleDescs = {
        tr("the assistant sees the scene and the selection"),
        tr("reads and edits project files"),
        tr("writes a file with your confirmation"),
    };
    for (int i = 0; i < examples.size(); ++i) {
        auto* row = new QWidget(container);
        row->setStyleSheet(QStringLiteral("background: transparent;"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        auto* code = new QPushButton(examples[i], row);
        code->setCursor(Qt::PointingHandCursor);
        code->setStyleSheet(QString("QPushButton { background-color: %1; color: %2; border: none; border-radius: 4px; padding: 0 6px; font-family: Consolas, monospace; font-size: 12px; }").arg(raised, bright));
        h->addWidget(code);
        auto* desc = new QLabel(QStringLiteral("\u2014 ") + exampleDescs[i], row);
        desc->setWordWrap(true);
        desc->setStyleSheet(QString("background: transparent; color: %1; font-size: 12px;").arg(dim));
        h->addWidget(desc, 1);
        v->addWidget(row);
        connect(code, &QPushButton::clicked, this, [this, example = examples[i], onClose]() {
            m_input->setText(example);
            onClose();
        });
    }

    // Commands.
    addSection(tr("Commands"));
    addRow(QStringLiteral("<span style=\"color:%1\">/profile</span> %2").arg(bright, tr("provider profiles")));
    addRow(QStringLiteral("<span style=\"color:%1\">/model</span> · <span style=\"color:%1\">/quality</span> %2").arg(bright, tr("model and answer quality")));
    addRow(QStringLiteral("<span style=\"color:%1\">/clear</span> %2 · <span style=\"color:%1\">/help</span> %3").arg(bright, tr("clear context"), tr("all commands")));

    // Tip.
    addSection(tr("Tip"));
    addRow(tr("The dialog survives a restart. The assistant answers in your language and can ask clarifying questions \u2014 answer them right in the card."));

    v->addStretch(1);

    return container;
}

void NauAIAssistantPanel::scrollToBottom()
{
    if (auto* bar = m_chatArea->verticalScrollBar()) {
        QTimer::singleShot(0, this, [bar]() { bar->setValue(bar->maximum()); });
    }
}

void NauAIAssistantPanel::setStatus(Status status)
{
    auto& theme = Nau::Theme::current();
    QColor color;
    QString text;
    switch (status) {
        case Status::Ready: color = theme.colorSuccess(); text = tr("ready"); break;
        case Status::Streaming: color = theme.colorAccent(); text = tr("streaming"); break;
        case Status::Error: color = theme.colorDanger(); text = tr("error"); break;
        case Status::WaitingInput: color = QColor(224, 160, 48); text = tr("waiting for answer"); break;
    }
    m_statusDot->setStyleSheet(QString("background-color: %1; border-radius: 4px;").arg(color.name()));
    m_statusLabel->setText(text);
    m_statusLabel->setStyleSheet(QString("color: %1;").arg(theme.paletteLogger().color(NauPalette::Role::Foreground).name()));

    if (m_sendButton != nullptr) {
        m_sendButton->setIcon(status == Status::Streaming ? theme.iconStop() : theme.iconSendPrimaryStyle());
    }
}

void NauAIAssistantPanel::applyTheme()
{
    auto& theme = Nau::Theme::current();
    const NauPalette palette = theme.paletteLogger();

    if (m_confirmCard != nullptr) {
        const QColor accent = theme.colorAccent();
        m_confirmCard->setObjectName(QStringLiteral("aiConfirmCard"));
        m_confirmCard->setStyleSheet(QString("QFrame#aiConfirmCard { background-color: %1; border: 1px solid %2; border-radius: 8px; }")
            .arg(withAlpha(accent, 36), withAlpha(accent, 160)));
        m_confirmLabel->setStyleSheet(QString("background: transparent; border: none; color: %1;")
            .arg(palette.color(NauPalette::Role::ForegroundBrightText).name()));
    }
}


QString NauAIAssistantPanel::qualityLabel(int index)
{
    return QObject::tr(qualityNames[clampQuality(index)]);
}
