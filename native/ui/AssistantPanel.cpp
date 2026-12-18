#include "ui/AssistantPanel.h"

#include "core/AgentTools.h"
#include "core/RemoteJobs.h"

#include <QAction>
#include <QCheckBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kRenderDelayMs = 100;
constexpr int kTokenTimeoutMs = 15000;
constexpr qsizetype kMaxFileChars = 100 * 1024;
constexpr qsizetype kMaxErrorChars = 400;

const char* const kSystemPrompt =
    "You are the AI assistant inside JEditor Native, a lightweight Python IDE. Answer questions about the user's "
    "code and project. When the user shares the current file, refer to it by line where that helps. Prefer short, "
    "concrete answers with code blocks the user can paste; say when you are unsure.";

const char* const kAgentPrompt =
    "\n\nAgent mode is on: you can read, search and edit files in the user's project with the tools. Read a file "
    "before editing it, make small focused edits with edit_file, and create files only when needed. The user approves "
    "each edit; when one is declined, ask before trying something else. Finish with a short summary of what changed.";
constexpr qsizetype kMaxToolResultChars = 200 * 1024;

QString fenced(const QString& text) {
    return QStringLiteral("```\n%1\n```\n").arg(text);
}

}  // namespace

AssistantPanel::AssistantPanel(std::function<Context()> context, QStringList command, QWidget* parent)
    : QWidget(parent), context_(std::move(context)), command_(std::move(command)), transcript_(new QTextBrowser(this)),
      input_(new QPlainTextEdit(this)), includeFile_(new QCheckBox(tr("Include the current file"), this)),
      agentMode_(new QCheckBox(tr("Agent mode (Claude can edit files after you approve)"), this)),
      send_(new QPushButton(tr("Send"), this)), stop_(new QPushButton(tr("Stop"), this)), status_(new QLabel(this)),
      renderTimer_(new QTimer(this)) {
    transcript_->setOpenExternalLinks(true);
    transcript_->setPlaceholderText(tr("Ask Claude about your code. Ctrl+Enter sends."));
    input_->setPlaceholderText(tr("Ask a question"));
    input_->setMaximumHeight(input_->fontMetrics().lineSpacing() * 5);
    includeFile_->setChecked(true);
    auto* newChat = new QPushButton(tr("New Chat"), this);
    auto* bar = new QHBoxLayout;
    bar->addWidget(includeFile_);
    bar->addWidget(agentMode_);
    agentMode_->setVisible(false);
    bar->addWidget(status_, 1);
    bar->addWidget(newChat);
    bar->addWidget(stop_);
    bar->addWidget(send_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(transcript_, 1);
    layout->addWidget(input_);
    layout->addLayout(bar);
    renderTimer_->setSingleShot(true);
    renderTimer_->setInterval(kRenderDelayMs);
    connect(renderTimer_, &QTimer::timeout, this, &AssistantPanel::render);
    connect(send_, &QPushButton::clicked, this, [this] { send(input_->toPlainText()); });
    connect(stop_, &QPushButton::clicked, this, &AssistantPanel::stop);
    connect(newChat, &QPushButton::clicked, this, &AssistantPanel::newChat);
    auto* shortcut = new QAction(this);
    shortcut->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    shortcut->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QAction::triggered, send_, &QPushButton::click);
    input_->addAction(shortcut);
    updateButtons();
}

AssistantPanel::~AssistantPanel() {
    if (process_) {
        process_->disconnect(this);
        process_->kill();
    }
}

// 只在工作執行緒呼叫：ant 取權杖是另一個程序 / Worker only: fetching an ant token runs another process.
AssistantPanel::Credential AssistantPanel::findCredential() {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    if (const QString key = environment.value(QStringLiteral("ANTHROPIC_API_KEY")); !key.isEmpty()) {
        return {key, false};
    }
    if (const QString token = environment.value(QStringLiteral("ANTHROPIC_AUTH_TOKEN")); !token.isEmpty()) {
        return {token, true};
    }
    const QString ant = trustedClient(QStringLiteral("ant"), environment, {});
    if (!ant.isEmpty()) {
        QProcess process;
        process.start(ant, {QStringLiteral("auth"), QStringLiteral("print-credentials"), QStringLiteral("--access-token")});
        if (process.waitForFinished(kTokenTimeoutMs) && process.exitCode() == 0) {
            const QString token = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
            if (!token.isEmpty()) {
                return {token, true};
            }
        }
    }
    return {{}, false, tr("Sign in with ant auth login in a terminal, or set ANTHROPIC_API_KEY, then restart the editor.")};
}

void AssistantPanel::setToolRunner(ToolRunner runner) {
    tools_ = std::move(runner);
    agentMode_->setVisible(static_cast<bool>(tools_));
}

void AssistantPanel::send(const QString& question) {
    if (question.trimmed().isEmpty() || process_ || resolving_ || runningTools_) {
        return;
    }
    questionStart_ = history_.size();
    rounds_ = 0;
    QString prompt;
    const Context context = context_ ? context_() : Context{};
    if (includeFile_->isChecked() && !context.path.isEmpty()) {
        prompt = QStringLiteral("Current file: %1\n").arg(context.path) + fenced(context.text.left(kMaxFileChars));
        if (!context.selection.isEmpty()) {
            prompt += QStringLiteral("Selected text:\n") + fenced(context.selection);
        }
        prompt += u'\n';
    }
    prompt += question.trimmed();
    history_.append({QStringLiteral("user"), QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt}}}});
    markdown_ += QStringLiteral("\n\n**%1** %2\n\n**Claude:** ").arg(tr("You:"), question.trimmed());
    input_->clear();
    render();
    resolving_ = true;
    status_->setText(tr("Connecting…"));
    updateButtons();
    auto* watcher = new QFutureWatcher<Credential>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        resolving_ = false;
        const Credential credential = watcher->result();
        if (!credential.problem.isEmpty()) {
            abandon(credential.problem);
            return;
        }
        credential_ = credential;
        start();
    });
    watcher->setFuture(QtConcurrent::run(&AssistantPanel::findCredential));
}

void AssistantPanel::start() {
    const Credential& credential = credential_;
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QStringList program = command_;
    if (program.isEmpty()) {
        program = {trustedClient(QStringLiteral("curl"), environment, {})};
    }
    if (program.first().isEmpty()) {
        abandon(tr("curl.exe was not found on PATH."));
        return;
    }
    auto* process = new QProcess(this);
    process_ = process;
    QProcessEnvironment child = environment;
    child.insert(QLatin1String(kClaudeCredentialVariable), credential.value);
    process->setProcessEnvironment(child);
    stream_ = ClaudeStream();
    connect(process, &QProcess::readyReadStandardOutput, this, &AssistantPanel::readStream);
    connect(process, &QProcess::finished, this, &AssistantPanel::finished);
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finished();
        }
    });
    process->start(program.first(), program.mid(1) + claudeCurlArguments(credential.bearer));
    const bool agent = tools_ && agentMode_->isChecked();
    const QString system = QString::fromLatin1(kSystemPrompt) + (agent ? QString::fromLatin1(kAgentPrompt) : QString());
    process->write(claudeRequestBody(system, history_, QStringLiteral("high"), kClaudeMaxTokens, agent ? agentToolDefinitions() : QJsonArray()));
    process->closeWriteChannel();
    status_->setText(tr("Claude is answering…"));
    updateButtons();
}

void AssistantPanel::readStream() {
    if (!process_) {
        return;
    }
    stream_.feed(process_->readAllStandardOutput());
    markdown_ += stream_.takeText();
    if (!renderTimer_->isActive()) {
        renderTimer_->start();
    }
}

void AssistantPanel::finished() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    stream_.feed(process->readAllStandardOutput());
    const QString curlError = QString::fromUtf8(process->readAllStandardError()).trimmed().left(kMaxErrorChars);
    process->deleteLater();
    stream_.finish();
    markdown_ += stream_.takeText();
    if (!stream_.error().isEmpty()) {
        abandon(stream_.error() + (curlError.isEmpty() ? QString() : u' ' + curlError));
        return;
    }
    if (stream_.stopReason() == QLatin1String("refusal")) {
        abandon(tr("Claude declined this request."));
        return;
    }
    history_.append({QStringLiteral("assistant"), stream_.content()});
    // 只有正常要求用工具時才執行；被 max_tokens 截斷的工具呼叫不可信
    // Tools run only on a tool_use stop; a call cut off by max_tokens cannot be trusted.
    if (stream_.stopReason() == QLatin1String("tool_use") && tools_ && agentMode_->isChecked()) {
        runTools();
        return;
    }
    if (stream_.stopReason() == QLatin1String("max_tokens")) {
        markdown_ += QStringLiteral("\n\n> ") + tr("The answer reached its length limit and was cut off.");
    }
    status_->clear();
    render();
    updateButtons();
}

void AssistantPanel::runTools() {
    pendingCalls_.clear();
    pendingResults_ = {};
    for (const QJsonValue& block : history_.last().content) {
        if (block.toObject().value("type").toString() == QLatin1String("tool_use")) {
            pendingCalls_.append(block.toObject());
        }
    }
    if (++rounds_ > kMaxAgentRounds) {
        abandon(tr("Stopped after %1 tool rounds. Ask again to continue.").arg(kMaxAgentRounds));
        return;
    }
    runningTools_ = true;
    status_->setText(tr("Working…"));
    updateButtons();
    runNextTool();
}

// 一次執行一個工具，編輯的確認對話框才會依序出現 / One tool at a time, so edit approvals appear in order.
void AssistantPanel::runNextTool() {
    if (pendingCalls_.isEmpty()) {
        runningTools_ = false;
        history_.append({QStringLiteral("user"), pendingResults_});
        render();
        start();
        return;
    }
    const QJsonObject call = pendingCalls_.takeFirst();
    const QString id = call.value("id").toString();
    const QString name = call.value("name").toString();
    const QJsonObject input = call.value("input").toObject();
    const QString problem = stream_.toolInputValid(id) ? validateAgentInput(name, input) : tr("The tool input was incomplete.");
    const QString target = input.value("path").toString(input.value("query").toString(input.value("filter").toString()));
    markdown_ += QStringLiteral("\n\n> %1 `%2` %3\n\n").arg(tr("Tool:"), name, target);
    render();
    if (!problem.isEmpty()) {
        pendingResults_.append(agentToolResult(id, problem, true));
        runNextTool();
        return;
    }
    tools_(name, input, [this, id, generation = generation_](const QString& text, bool isError) {
        if (generation != generation_ || !runningTools_) {
            return;
        }
        pendingResults_.append(agentToolResult(id, text.left(kMaxToolResultChars), isError));
        QMetaObject::invokeMethod(this, &AssistantPanel::runNextTool, Qt::QueuedConnection);
    });
}

void AssistantPanel::abandon(const QString& note) {
    markdown_ += QStringLiteral("\n\n> ") + note;
    history_.resize(std::min(history_.size(), questionStart_));
    runningTools_ = false;
    ++generation_;
    status_->clear();
    render();
    updateButtons();
}

void AssistantPanel::render() {
    transcript_->setMarkdown(markdown_);
    transcript_->verticalScrollBar()->setValue(transcript_->verticalScrollBar()->maximum());
}

void AssistantPanel::stop() {
    if (!process_ && !runningTools_) {
        return;
    }
    if (QProcess* process = std::exchange(process_, nullptr)) {
        process->disconnect(this);
        process->kill();
        process->deleteLater();
    }
    abandon(tr("Stopped."));
}

void AssistantPanel::newChat() {
    stop();
    history_.clear();
    markdown_.clear();
    render();
}

void AssistantPanel::updateButtons() {
    const bool busy = process_ || resolving_ || runningTools_;
    send_->setEnabled(!busy);
    stop_->setEnabled(process_ != nullptr || runningTools_);
}

}  // namespace je
