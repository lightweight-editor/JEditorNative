#include "ui/AssistantPanel.h"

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

QString fenced(const QString& text) {
    return QStringLiteral("```\n%1\n```\n").arg(text);
}

}  // namespace

AssistantPanel::AssistantPanel(std::function<Context()> context, QStringList command, QWidget* parent)
    : QWidget(parent), context_(std::move(context)), command_(std::move(command)), transcript_(new QTextBrowser(this)),
      input_(new QPlainTextEdit(this)), includeFile_(new QCheckBox(tr("Include the current file"), this)),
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

void AssistantPanel::send(const QString& question) {
    if (question.trimmed().isEmpty() || process_ || resolving_) {
        return;
    }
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
            markdown_ += QStringLiteral("\n\n> ") + credential.problem;
            history_.removeLast();
            status_->clear();
            render();
            updateButtons();
            return;
        }
        start(credential);
    });
    watcher->setFuture(QtConcurrent::run(&AssistantPanel::findCredential));
}

void AssistantPanel::start(const Credential& credential) {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QStringList program = command_;
    if (program.isEmpty()) {
        program = {trustedClient(QStringLiteral("curl"), environment, {})};
    }
    if (program.first().isEmpty()) {
        markdown_ += QStringLiteral("\n\n> ") + tr("curl.exe was not found on PATH.");
        history_.removeLast();
        render();
        updateButtons();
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
    process->write(claudeRequestBody(QString::fromLatin1(kSystemPrompt), history_));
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
        markdown_ += QStringLiteral("\n\n> ") + stream_.error() + (curlError.isEmpty() ? QString() : u' ' + curlError);
        history_.removeLast();
    } else if (stream_.stopReason() == QLatin1String("refusal")) {
        markdown_ += QStringLiteral("\n\n> ") + tr("Claude declined this request.");
        history_.removeLast();
    } else {
        history_.append({QStringLiteral("assistant"), stream_.content()});
    }
    status_->clear();
    render();
    updateButtons();
}

void AssistantPanel::render() {
    transcript_->setMarkdown(markdown_);
    transcript_->verticalScrollBar()->setValue(transcript_->verticalScrollBar()->maximum());
}

void AssistantPanel::stop() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    process->kill();
    process->deleteLater();
    markdown_ += QStringLiteral("\n\n> ") + tr("Stopped.");
    history_.removeLast();
    status_->clear();
    render();
    updateButtons();
}

void AssistantPanel::newChat() {
    stop();
    history_.clear();
    markdown_.clear();
    render();
}

void AssistantPanel::updateButtons() {
    const bool busy = process_ || resolving_;
    send_->setEnabled(!busy);
    stop_->setEnabled(process_ != nullptr);
}

}  // namespace je
