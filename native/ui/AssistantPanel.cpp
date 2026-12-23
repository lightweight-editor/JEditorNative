#include "ui/AssistantPanel.h"
#include "ui/AdaptiveStyle.h"
#include "ui/IconButton.h"

#include "core/AgentTools.h"
#include "core/ClaudeModels.h"
#include "core/RemoteJobs.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kBackendCharacters = 14;
constexpr int kRenderDelayMs = 100;
constexpr int kTokenTimeoutMs = 15000;
constexpr qsizetype kMaxFileChars = 100 * 1024;
constexpr qsizetype kMaxErrorChars = 400;
/// 命令列工具的輸出上限；超過就停下，免得失控的程式塞爆記憶體
/// The output cap for a command-line tool; past it the tool is stopped so a runaway one cannot fill memory.
constexpr qsizetype kMaxCliOutput = 8 * 1024 * 1024;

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
      agentMode_(new QCheckBox(tr("Agent mode"), this)),
      backends_(new QComboBox(this)), commandButton_(new QToolButton(this)), send_(new QPushButton(tr("Send"), this)),
      stop_(new QPushButton(tr("Stop"), this)), status_(new QLabel(this)), renderTimer_(new QTimer(this)) {
    transcript_->setOpenExternalLinks(true);
    transcript_->setPlaceholderText(tr("Ask the AI assistant about your code. Ctrl+Enter sends."));
    input_->setPlaceholderText(tr("Ask a question"));
    AdaptiveStyle::setFramed(input_);
    agentMode_->setToolTip(tr("Claude can edit files after you approve"));
    input_->setMaximumHeight(input_->fontMetrics().lineSpacing() * 5);
    includeFile_->setChecked(true);
    for (const AssistantBackend& backend : assistantBackends()) {
        backends_->addItem(tr(backend.label.toUtf8().constData()), backend.id);
    }
    backends_->setToolTip(tr("Which AI answers: the Claude API or an AI command-line tool installed on this computer"));
    backends_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    backends_->setMinimumContentsLength(kBackendCharacters);
    commandButton_->setText(tr("Command…"));
    commandButton_->setToolTip(tr("Edit the command line used for this assistant"));
    showIconOnly(commandButton_, IconId::Settings);
    status_->setMinimumWidth(0);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* newChat = new QPushButton(icon(IconId::Plus), tr("New Chat"), this);
    // 側邊的面板很窄，所以分成三列：上面選模型，輸入框，下面是選項與送出
    // A side panel is narrow, hence three rows: the model on top, the input, then the options and Send.
    auto* top = new QHBoxLayout;
    top->setSpacing(toolBarSpacing());
    top->addWidget(backends_, 1);
    top->addWidget(commandButton_);
    top->addWidget(newChat);
    auto* choices = new QHBoxLayout;
    choices->setSpacing(uiUnit() / 2);
    choices->addWidget(includeFile_);
    choices->addWidget(agentMode_);
    choices->addStretch();
    agentMode_->setVisible(false);
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(toolBarSpacing());
    bottom->addWidget(status_, 1);
    bottom->addWidget(stop_);
    bottom->addWidget(send_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    layout->addLayout(top);
    layout->addWidget(transcript_, 1);
    layout->addWidget(input_);
    layout->addLayout(choices);
    layout->addLayout(bottom);
    renderTimer_->setSingleShot(true);
    renderTimer_->setInterval(kRenderDelayMs);
    connect(renderTimer_, &QTimer::timeout, this, &AssistantPanel::render);
    connect(send_, &QPushButton::clicked, this, [this] { send(input_->toPlainText()); });
    connect(stop_, &QPushButton::clicked, this, &AssistantPanel::stop);
    connect(newChat, &QPushButton::clicked, this, &AssistantPanel::newChat);
    connect(commandButton_, &QToolButton::clicked, this, [this] {
        if (backendId_ == QLatin1String(kAssistantApiBackend)) {
            chooseModel();
        } else if (usesOpenAi()) {
            editEndpoint();
        } else {
            editCommand();
        }
    });
    connect(backends_, &QComboBox::activated, this, [this](int index) {
        const QString id = backends_->itemData(index).toString();
        saveAssistantBackend(id);
        setBackend(id);
    });
    auto* shortcut = new QAction(this);
    shortcut->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    shortcut->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QAction::triggered, send_, &QPushButton::click);
    input_->addAction(shortcut);
    showModel();
    setBackend(savedAssistantBackend());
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
    agentMode_->setVisible(tools_ && backendId_ == QLatin1String(kAssistantApiBackend));
}

void AssistantPanel::setBackend(const QString& id) {
    const QString chosen = assistantBackend(id).id;
    if (chosen == backendId_) {
        return;
    }
    const bool switching = !backendId_.isEmpty();
    stop();
    backendId_ = chosen;
    backends_->setCurrentIndex(backends_->findData(chosen));
    const bool api = chosen == QLatin1String(kAssistantApiBackend);
    // 代理模式的工具只接在 Claude API；命令列工具用自己的權限設定改檔案
    // Agent tools are wired to the Claude API only; command-line tools change files under their own permissions.
    agentMode_->setVisible(tools_ && api);
    commandButton_->setText(api ? tr("Model…") : usesOpenAi() ? tr("Endpoint…") : tr("Command…"));
    commandButton_->setToolTip(api            ? tr("Choose the Claude model")
                               : usesOpenAi() ? tr("Choose the server address and model for this assistant")
                                              : tr("Edit the command line used for this assistant"));
    history_.clear();
    cliHistory_.clear();
    if (switching && !markdown_.isEmpty()) {
        markdown_ += QStringLiteral("\n\n> ") + tr("Now answering with %1. Earlier messages are not sent.").arg(backends_->currentText());
        render();
    }
    updateButtons();
}

QString AssistantPanel::speaker() const {
    if (backendId_ == QLatin1String(kAssistantApiBackend)) {
        return QStringLiteral("Claude");
    }
    const QString label = backends_->currentText();
    return label.left(label.indexOf(QStringLiteral(" ("))).trimmed();
}

void AssistantPanel::editCommand() {
    bool ok = false;
    const QString command = QInputDialog::getText(
        this, tr("Assistant Command"),
        tr("Command line for %1. The question goes in on standard input, or replaces {prompt} when an argument "
           "contains it. The tool runs in the project folder.")
            .arg(backends_->currentText()),
        QLineEdit::Normal, assistantCommand(backendId_), &ok);
    if (ok) {
        saveAssistantCommand(backendId_, command);
    }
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
    markdown_ += QStringLiteral("\n\n**%1** %2\n\n**%3:** ").arg(tr("You:"), question.trimmed(), speaker());
    input_->clear();
    render();
    if (usesOpenAi()) {
        startOpenAi(question.trimmed(), prompt);
        return;
    }
    if (backendId_ != QLatin1String(kAssistantApiBackend)) {
        startCli(question.trimmed(), prompt);
        return;
    }
    model_ = savedClaudeModel();
    // 代理模式會換掉 system 與工具清單，之前的思考區塊就失效了
    // Agent mode replaces the system prompt and tools, which voids the earlier thinking blocks.
    if (const bool agent = tools_ && agentMode_->isChecked(); agent != std::exchange(agent_, agent)) {
        history_ = withoutThinking(history_);
        questionStart_ = history_.size();
    }
    history_.append({QStringLiteral("user"), QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt}}}});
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
    const QString system = QString::fromLatin1(kSystemPrompt) + (agent_ ? QString::fromLatin1(kAgentPrompt) : QString());
    ClaudeRequest request{.model = model_, .system = system};
    request.tools = agent_ ? agentToolDefinitions() : QJsonArray();
    process->write(claudeRequestBody(request, history_));
    process->closeWriteChannel();
    status_->setText(tr("Claude is answering…"));
    updateButtons();
}

// 命令列工具：問題（含先前的問答）從標準輸入或參數送入，輸出原樣顯示
// A command-line tool: the question, with the earlier exchanges, goes in on standard input or as an argument, and
// the output is shown as it arrives.
void AssistantPanel::startCli(const QString& question, const QString& prompt) {
    const Context context = context_ ? context_() : Context{};
    const QString full = cliConversationPrompt(cliHistory_, prompt);
    const AssistantInvocation invocation =
        assistantInvocation(assistantCommand(backendId_), full, QProcessEnvironment::systemEnvironment(), context.root);
    if (!invocation.problem.isEmpty()) {
        abandon(invocation.problem);
        return;
    }
    cliQuestion_ = question;
    cliAnswer_.clear();
    cliErrors_.clear();
    cliAnsi_.reset();
    cliDecoder_.resetState();
    auto* process = new QProcess(this);
    process_ = process;
    if (!context.root.isEmpty()) {
        process->setWorkingDirectory(context.root);
    }
    connect(process, &QProcess::readyReadStandardOutput, this, &AssistantPanel::readCli);
    // 只留結尾：命令列工具常先印橫幅，真正的錯誤在最後
    // Keep the end: command-line tools often print a banner first and the real error last.
    connect(process, &QProcess::readyReadStandardError, this, [this] {
        if (process_) {
            cliErrors_ = (cliErrors_ + QString::fromUtf8(process_->readAllStandardError())).right(kMaxErrorChars);
        }
    });
    connect(process, &QProcess::finished, this, &AssistantPanel::finishedCli);
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finishedCli();
        }
    });
    process->start(invocation.program, invocation.arguments);
    if (invocation.promptOnStdin) {
        process->write(full.toUtf8());
    }
    // 不讀標準輸入的工具也要看到結尾，免得等輸入而卡住 / Even a tool that ignores stdin must see its end, or it may wait.
    process->closeWriteChannel();
    status_->setText(tr("%1 is answering…").arg(speaker()));
    updateButtons();
}

// 清單外的模型可以自己輸入代號，新模型推出時不必等編輯器更新
// A model outside the list can be entered by ID, so a new one needs no editor update.
void AssistantPanel::chooseModel() {
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const QString current = savedClaudeModel();
    bool listed = false;
    for (const ClaudeModel& model : claudeModels()) {
        QAction* action = menu->addAction(QStringLiteral("%1\t%2").arg(model.name, model.id), this, [this, id = model.id] { setModel(id); });
        action->setCheckable(true);
        action->setChecked(model.id == current);
        listed = listed || model.id == current;
    }
    menu->addSeparator();
    QAction* other = menu->addAction(tr("Other Model…"), this, [this, current] {
        bool ok = false;
        const QString id = QInputDialog::getText(this, tr("Claude Model"), tr("Model ID:"), QLineEdit::Normal, current, &ok).trimmed();
        if (ok && !validClaudeModel(id)) {
            emit message(tr("That is not a model ID."));
        } else if (ok) {
            setModel(id);
        }
    });
    other->setCheckable(true);
    other->setChecked(!listed);
    menu->popup(commandButton_->mapToGlobal(QPoint(0, commandButton_->height())));
}

void AssistantPanel::setModel(const QString& id) {
    saveClaudeModel(id);
    showModel();
}

void AssistantPanel::showModel() {
    const int row = backends_->findData(QLatin1String(kAssistantApiBackend));
    backends_->setItemText(row, QStringLiteral("%1 (%2)").arg(tr("Claude API"), savedClaudeModel()));
}

bool AssistantPanel::usesOpenAi() const {
    return backendId_ == QLatin1String(kAssistantOpenAiBackend);
}

void AssistantPanel::editEndpoint() {
    OpenAiEndpoint endpoint = savedOpenAiEndpoint();
    bool ok = false;
    const QString url = QInputDialog::getText(this, tr("OpenAI-Compatible API"),
                                              tr("Server address, such as https://api.openai.com/v1 or http://localhost:11434/v1 "
                                                 "for Ollama. OPENAI_API_KEY is sent to https addresses only."),
                                              QLineEdit::Normal, endpoint.baseUrl, &ok);
    if (!ok) {
        return;
    }
    if (openAiChatUrl(url).isEmpty()) {
        emit message(tr("The server address must start with http:// or https://"));
        return;
    }
    const QString model = QInputDialog::getText(this, tr("OpenAI-Compatible API"), tr("Model name:"), QLineEdit::Normal,
                                                endpoint.model, &ok);
    if (ok && !model.trimmed().isEmpty()) {
        saveOpenAiEndpoint({url, model});
    }
}

// OpenAI 相容的服務：和 Claude 一樣經 curl 串流，對話記憶和命令列工具一樣是先前的問答
// An OpenAI-compatible service: streamed through curl like Claude, with the earlier exchanges as its memory like the
// command-line tools.
void AssistantPanel::startOpenAi(const QString& question, const QString& prompt) {
    const OpenAiEndpoint endpoint = savedOpenAiEndpoint();
    const QString url = openAiChatUrl(endpoint.baseUrl);
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QStringList program = command_;
    if (program.isEmpty()) {
        program = {trustedClient(QStringLiteral("curl"), environment, {})};
    }
    if (url.isEmpty() || endpoint.model.isEmpty()) {
        abandon(tr("Choose the server address and model with Endpoint…"));
        return;
    }
    if (program.first().isEmpty()) {
        abandon(tr("curl.exe was not found on PATH."));
        return;
    }
    const QString key = environment.value(QLatin1String(kOpenAiKeyEnvironment));
    const bool withKey = !key.isEmpty() && openAiSendsKey(url);
    QProcessEnvironment child = environment;
    child.remove(QLatin1String(kOpenAiCredentialVariable));
    if (withKey) {
        child.insert(QLatin1String(kOpenAiCredentialVariable), key);
    }
    cliQuestion_ = question;
    cliAnswer_.clear();
    openAi_ = OpenAiStream();
    auto* process = new QProcess(this);
    process_ = process;
    process->setProcessEnvironment(child);
    connect(process, &QProcess::readyReadStandardOutput, this, &AssistantPanel::readOpenAi);
    connect(process, &QProcess::finished, this, &AssistantPanel::finishedOpenAi);
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finishedOpenAi();
        }
    });
    process->start(program.first(), program.mid(1) + openAiCurlArguments(url, withKey));
    process->write(openAiRequestBody(endpoint.model, QString::fromLatin1(kSystemPrompt), cliHistory_, prompt));
    process->closeWriteChannel();
    status_->setText(tr("%1 is answering…").arg(endpoint.model));
    updateButtons();
}

void AssistantPanel::readOpenAi() {
    if (!process_) {
        return;
    }
    openAi_.feed(process_->readAllStandardOutput());
    const QString text = openAi_.takeText();
    cliAnswer_ += text;
    markdown_ += text;
    if (!renderTimer_->isActive()) {
        renderTimer_->start();
    }
}

void AssistantPanel::finishedOpenAi() {
    if (!process_) {
        return;
    }
    readOpenAi();
    QProcess* process = std::exchange(process_, nullptr);
    const QString curlError = QString::fromUtf8(process->readAllStandardError()).trimmed().left(kMaxErrorChars);
    const QString startError = process->error() == QProcess::FailedToStart ? process->errorString() : QString();
    process->deleteLater();
    openAi_.finish();
    const QString rest = openAi_.takeText();
    cliAnswer_ += rest;
    markdown_ += rest;
    if (!openAi_.error().isEmpty() || !startError.isEmpty()) {
        const QString detail = curlError.isEmpty() ? startError : curlError;
        abandon(openAi_.error() + (detail.isEmpty() ? QString() : u' ' + detail));
        return;
    }
    if (openAi_.finishReason() == QLatin1String("length")) {
        markdown_ += QStringLiteral("\n\n> ") + tr("The answer reached its length limit and was cut off.");
    }
    cliHistory_.append({cliQuestion_, cliAnswer_.trimmed()});
    status_->clear();
    render();
    updateButtons();
}

void AssistantPanel::readCli() {
    if (!process_) {
        return;
    }
    const QString text = cliPlainText(cliAnsi_, cliDecoder_.decode(process_->readAllStandardOutput()));
    cliAnswer_ += text;
    markdown_ += text;
    if (cliAnswer_.size() > kMaxCliOutput) {
        stop();
        return;
    }
    if (!renderTimer_->isActive()) {
        renderTimer_->start();
    }
}

void AssistantPanel::finishedCli() {
    if (!process_) {
        return;
    }
    readCli();
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    const bool failed = process->error() == QProcess::FailedToStart || process->exitStatus() != QProcess::NormalExit
                        || process->exitCode() != 0;
    const QString errors = (cliErrors_ + QString::fromUtf8(process->readAllStandardError())).trimmed().right(kMaxErrorChars);
    const QString startError = process->errorString();
    process->deleteLater();
    if (failed) {
        abandon(tr("The assistant command failed.") + u' ' + (errors.isEmpty() ? startError : errors));
        return;
    }
    if (cliAnswer_.trimmed().isEmpty()) {
        abandon(tr("The assistant command gave no answer.") + (errors.isEmpty() ? QString() : u' ' + errors));
        return;
    }
    cliHistory_.append({cliQuestion_, cliAnswer_.trimmed()});
    status_->clear();
    render();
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
    history_.append({QStringLiteral("assistant"), replayableContent(stream_.content())});
    // 只有正常要求用工具時才執行；被 max_tokens 截斷的工具呼叫不可信
    // Tools run only on a tool_use stop; a call cut off by max_tokens cannot be trusted.
    if (stream_.stopReason() == QLatin1String("tool_use") && agent_) {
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
