// MainWindow 的 AI 代理狀態：狀態列的按鈕、終端機分頁的標記、通知，以及給編輯器外的代理用的 hook。
// The AI agents part of MainWindow: the button in the status bar, the marks on terminal tabs, notifications, and the hooks for
// agents outside the editor.

#include "ui/MainWindow.h"

#include "core/AgentLaunch.h"
#include "core/AgentLimitWatch.h"
#include "core/Checkpoints.h"
#include "core/LaunchRequest.h"
#include "core/McpProtocol.h"
#include "core/ProjectRoot.h"
#include "core/Settings.h"
#include "core/WorktreeOverview.h"
#include "ui/AgentLaunchForm.h"
#include "ui/AgentLimitsView.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentPanel.h"
#include "ui/AgentWatch.h"
#include "ui/GitIntegration.h"
#include "ui/McpBridge.h"
#include "ui/NotificationCenter.h"
#include "ui/SharedDebug.h"
#include "ui/TerminalPanel.h"
#include "ui/ToolWindows.h"
#include "ui/WelcomePage.h"
#include "ui/TerminalWidget.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QFutureWatcher>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
// 等視窗出現之後再讀 / Read once the window is there.
constexpr int kFirstLimitsMs = 2000;
constexpr char kNotificationGroup[] = "Agents";
constexpr char kAgentsTool[] = "agents";
constexpr char kEscape[] = "\x1b";

}  // namespace

void MainWindow::createAgentMonitor() {
    agents_ = new AgentMonitor(QDir(configDirectory()).filePath(QStringLiteral("agents")), fileWatcher_, this);
    agentWatch_ = new AgentWatch(agents_, [this] { return terminal_->processes(); }, this);
    connect(agentWatch_, &AgentWatch::restingChanged, this, &MainWindow::saveRestingAgents);
    agentStatus_ = new QToolButton(this);
    agentStatus_->setObjectName(QStringLiteral("AgentStatus"));
    agentStatus_->setAutoRaise(true);
    agentStatus_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    agentStatus_->hide();
    connect(agentStatus_, &QToolButton::clicked, this, &MainWindow::showAgents);
    connect(terminal_, &TerminalPanel::agentChanged, agents_, &AgentMonitor::report);
    connect(terminal_, &TerminalPanel::agentGone, agents_, &AgentMonitor::forget);
    connect(agents_, &AgentMonitor::changed, this, [this] {
        terminal_->showAgents(agents_->everywhere());
        updateAgentStatus();
    });
    connect(agents_, &AgentMonitor::attention, this, &MainWindow::announceAgent);
    agentLimits_ = new AgentLimitWatch(configDirectory(), this);
    // 一輪結束時代理剛回報過 / An agent has just reported when a turn ends.
    connect(agents_, &AgentMonitor::changed, agentLimits_, &AgentLimitWatch::refreshSoon);
    QTimer::singleShot(kFirstLimitsMs, agentLimits_, &AgentLimitWatch::refresh);
    agentLimitStrip_ = new AgentLimitStrip(agentLimits_, this);
    connect(agentLimitStrip_, &AgentLimitStrip::clicked, this, &MainWindow::showAgentPanel);
}

void MainWindow::updateAgentStatus() {
    QList<AgentSession> shown = agents_->agents();
    shown.removeIf([this](const AgentSession& agent) { return agents_->isSeen(agent); });
    agentStatus_->setVisible(!shown.isEmpty());
    // 清單的第一個最需要處理 / The first in the list needs something most.
    toolWindows_->setBadge(QLatin1StringView(kAgentsTool), shown.isEmpty() ? std::nullopt : std::optional(agentTone(shown.constFirst().phase)));
    if (shown.isEmpty()) {
        return;
    }
    const AgentSession& first = shown.constFirst();
    QString text = agentText(first);
    if (shown.size() > 1) {
        text = tr("%1, and %2 more").arg(text).arg(shown.size() - 1);
    }
    agentStatus_->setIcon(agentIcon(first.phase));
    agentStatus_->setText(text);
    agentStatus_->setAccessibleName(text);
    agentStatus_->setToolTip(Qt::convertFromPlainText(first.message.isEmpty() ? tr("Click to go to it") : first.message));
}

void MainWindow::showAgents() {
    const QList<AgentSession> agents = agents_->agents();
    if (agents.size() == 1) {
        showAgent(agents.constFirst());
        return;
    }
    QMenu menu(this);
    for (const AgentSession& agent : agents) {
        const QString text = tr("%1 (%2)").arg(agentText(agent), timeAgo(agent.since));
        menu.addAction(agentIcon(agent.phase), QString(text).replace(u'&', QStringLiteral("&&")), this, [this, agent] { showAgent(agent); });
    }
    menu.exec(agentStatus_->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
}

void MainWindow::showAgent(const AgentSession& agent) {
    if (agent.phase == AgentSession::Phase::Done) {
        showReview();
        return;
    }
    if (showAgentTerminal(agent.terminal)) {
        return;
    }
    const QString where = agent.terminal.isEmpty() ? tr("%1 runs in a terminal outside the editor") : tr("%1 runs in the terminal of another editor window");
    statusBar()->showMessage(where.arg(agent.agent), kStatusMs);
}

bool MainWindow::showAgentTerminal(const QString& name) {
    TerminalWidget* terminal = terminal_->terminalNamed(name);
    if (terminal == nullptr) {
        return false;
    }
    showBottomPanel(terminal_);
    terminal_->showTerminal(terminal);
    terminal->setFocus();
    QList<AgentSession> inside = agents_->everywhere();
    inside.removeIf([&name](const AgentSession& agent) { return agent.terminal != name; });
    agents_->markSeen(inside);
    return true;
}

void MainWindow::markAgentsSeen() {
    agents_->markSeen(agents_->agents());
}

void MainWindow::reviewAgent(const AgentSession& agent) {
    agents_->markSeen({agent});
    belongsToProject(agent.folder, projectRoot_) ? showReview() : reviewProject(findProjectRoot(agent.folder));
}

void MainWindow::announceAgent(const AgentSession& agent) {
    const TerminalWidget* terminal = terminal_->terminalNamed(agent.terminal);
    // 人就在那個終端機前面 / The person is in front of that terminal already.
    if (terminal != nullptr && terminal->hasFocus() && isActiveWindow()) {
        return;
    }
    const bool done = agent.phase == AgentSession::Phase::Done;
    QList<NotificationAction> actions;
    if (terminal != nullptr) {
        actions.append({tr("Show Terminal"), [this, name = agent.terminal] { showAgentTerminal(name); }});
    }
    if (done) {
        actions.prepend({tr("Review Changes"), [this, agent] { showAgent(agent); }});
    }
    NotificationCenter::post(this, {.group = QLatin1StringView(kNotificationGroup), .title = agentText(agent), .content = agent.message, .actions = actions, .sticky = !done});
}

void MainWindow::forgetOwnAgents() {
    for (const QString& terminal : terminal_->openTerminals()) {
        agents_->forget(terminal);
    }
}

void MainWindow::addAgentHookActions(QMenu* menu) {
    QMenu* hooks = menu->addMenu(tr("Copy Status Hooks"));
    const auto copy = [this](const QJsonObject& json, const QString& file) {
        QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Indented)));
        statusBar()->showMessage(tr("Copied. Add it to %1 once, and the editor shows what the agent is doing in every terminal.").arg(file), kStatusMs);
    };
    addAction(hooks, QStringLiteral("Claude Code"), QKeySequence(), [copy] { copy(claudeStatusHooks(McpBridge::helperPath()), QStringLiteral("~/.claude/settings.json")); });
    addAction(hooks, QStringLiteral("Codex"), QKeySequence(), [copy] { copy(codexStatusHooks(McpBridge::helperPath()), QStringLiteral("~/.codex/hooks.json")); });
}

void MainWindow::startAgentWith(const QString& text) {
    if (text.size() <= kMaxAgentPrompt) {
        startAgentHere(text);
        return;
    }
    QApplication::clipboard()->setText(text);
    statusBar()->showMessage(tr("The text is too long to start an agent with, so it was copied. Paste it once the agent is ready."), kStatusMs);
    startAgentHere();
}

void MainWindow::sendToAgent(const QString& text) {
    QList<AgentSession> here;
    for (const AgentSession& agent : agents_->everywhere()) {
        if (terminal_->terminalNamed(agent.terminal) != nullptr) {
            here.append(agent);
        }
    }
    if (here.size() == 1) {
        offerToAgent(text, terminal_->terminalNamed(here.constFirst().terminal), &here.constFirst());
        return;
    }
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("agentTargets"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addSection(tr("Send to"));
    for (const AgentSession& agent : std::as_const(here)) {
        menu->addAction(agentIcon(agent.phase), agentText(agent).replace(u'&', QStringLiteral("&&")), this,
                        [this, text, agent] { offerToAgent(text, terminal_->terminalNamed(agent.terminal), &agent); });
    }
    if (here.isEmpty()) {
        QAction* start = menu->addAction(icon(IconId::Agent), tr("Start an Agent…"), this, [this, text] { startAgentWith(text); });
        start->setObjectName(QStringLiteral("startAgentWithText"));
        start->setEnabled(!projectRoot_.isEmpty());
        // 也許是認不出來的代理 / It may be an agent that is not recognized.
        if (TerminalWidget* current = terminal_->currentTerminal()) {
            menu->addAction(icon(IconId::Terminal), tr("The Current Terminal"), this,
                            [this, text, current = QPointer<TerminalWidget>(current)] { offerToAgent(text, current, nullptr); });
        }
        QAction* copy = menu->addAction(icon(IconId::Copy), tr("The Clipboard"), this, [this, text] {
            QApplication::clipboard()->setText(text);
            statusBar()->showMessage(tr("The text was copied."), kStatusMs);
        });
        copy->setObjectName(QStringLiteral("copyForAgent"));
    }
    const QList<QAction*> actions = menu->actions();
    menu->setActiveAction(*std::find_if(actions.cbegin(), actions.cend(), [](const QAction* action) { return !action->isSeparator() && action->isEnabled(); }));
    menu->popup(QCursor::pos());
}

void MainWindow::offerToAgent(const QString& text, TerminalWidget* terminal, const AgentSession* agent) {
    // 正在等核准時，貼上的內容可能被當成回答；只有代理自己回報的才確定是在等核准
    // While it waits for approval, pasted text could be taken for the answer. Only an agent's own report makes that certain.
    const bool asking = agent != nullptr && agent->phase == AgentSession::Phase::Waiting && agent->reportsItself();
    if (!asking && terminal != nullptr && terminal->offerText(text)) {
        showBottomPanel(terminal_);
        terminal_->showTerminal(terminal);
        terminal->setFocus();
        statusBar()->showMessage(tr("The text is in the terminal. Add to it if you like, then press Enter to send it."), kStatusMs);
        return;
    }
    QApplication::clipboard()->setText(text);
    statusBar()->showMessage(asking ? tr("%1 is waiting for an answer, so the text was copied instead. Paste it once you have answered.").arg(agent->agent)
                                    : tr("No agent is ready for pasted text in this window's terminals, so the text was copied instead."), kStatusMs);
}

void MainWindow::sendDebugStateToAgent() {
    sharedDebug_->describeStop(projectRoot_, this, [this](const QString& text) { sendToAgent(text); });
}

void MainWindow::recordAgentProgress(const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply) {
    const ProgressNote note{arguments.value("note").toString().simplified(), arguments.value("ready_for_review").toBool(), QDateTime::currentDateTimeUtc()};
    if (projectRoot_.isEmpty() || note.text.isEmpty()) {
        reply(mcpTextResult(projectRoot_.isEmpty() ? QStringLiteral("No project is open.") : QStringLiteral("The note is empty."), true));
        return;
    }
    auto saved = std::make_shared<bool>(false);
    checkpoints_->run(this, [saved, note](const CheckpointStore& store, const QString&) { *saved = store.isValid() && saveProgressNote(store, note); },
                      [this, saved, note, reply = std::move(reply)] {
        if (!*saved) {
            reply(mcpTextResult(QStringLiteral("The note could not be saved."), true));
            return;
        }
        reply(mcpTextResult(QStringLiteral("The user can see it.")));
        // 會自己回報狀態的代理，做完時已經有通知 / An agent that reports its state is announced when it is done anyway.
        if (note.ready && agents_->agents().isEmpty()) {
            NotificationCenter::post(this, {.group = QLatin1StringView(kNotificationGroup), .title = tr("Ready for review"), .content = note.text,
                                            .actions = {{tr("Review Changes"), [this] { showReview(); }}}});
        } else {
            statusBar()->showMessage(tr("Agent: %1").arg(note.text), kStatusMs);
        }
    });
}

void MainWindow::showAgentPanel() {
    auto* panel = findChild<AgentPanel*>();
    if (panel == nullptr) {
        panel = new AgentPanel(agents_, agentWatch_, agentLimits_, configDirectory(), bottomTabs_);
        toolWindows_->addPanel(QLatin1StringView(kAgentsTool), panel, tr("Agents"));
        panel->setProject(projectRoot_);
        connectAgentPanel(panel);
    }
    showBottomPanel(panel);
}

void MainWindow::openAgentPanelAtStart() {
    if (!std::exchange(agentPanelOffered_, true) && openSettings()->value(settings_keys::kAgentsOpen, true).toBool()) {
        showAgentPanel();
    }
}

void MainWindow::rememberAgentPanel() const {
    // 歡迎畫面、專注模式與放到最大時收起的，不是使用者關的 / What the welcome screen, a focus mode or a maximized tool hides was not closed by the user.
    if (!agentPanelOffered_ || projectRoot_.isEmpty() || hidesChrome() || !layoutBeforeMaximize_.isEmpty() || (welcome_ != nullptr && welcome_->isVisible())) {
        return;
    }
    const auto* panel = findChild<AgentPanel*>();
    const bool isTab = panel != nullptr && toolWindows_->homeOf(panel) == nullptr;
    openSettings()->setValue(settings_keys::kAgentsOpen, isTab || (panel != nullptr && toolWindows_->isShowing(panel)));
}

void MainWindow::connectAgentPanel(AgentPanel* panel) {
    connect(panel, &AgentPanel::startRequested, this, [this] { startAgentHere(); });
    connect(panel, &AgentPanel::worktreesRequested, git_, &GitIntegration::showWorktrees);
    connect(panel, &AgentPanel::resumeRequested, this, &MainWindow::resumeConversation);
    connect(panel, &AgentPanel::claudeLimitsRequested, this, &MainWindow::copyClaudeStatusLine);
    connect(panel, &AgentPanel::showRequested, this, [this](const AgentSession& agent) { showAgentTerminal(agent.terminal); });
    connect(panel, &AgentPanel::pendingRequested, this, [this](const AgentSession& agent) { goToAgent(agent, agent.turn()); });
    connect(panel, &AgentPanel::reviewRequested, this, &MainWindow::reviewAgent);
    connect(panel, &AgentPanel::restRequested, this, &MainWindow::restAgent);
    // Claude Code、Codex 與 Gemini CLI 都用 Esc 停下手上的事 / Claude Code, Codex and Gemini CLI all stop what they are doing on Esc.
    connect(panel, &AgentPanel::interruptRequested, this, [this](const AgentSession& agent) {
        if (TerminalWidget* terminal = terminal_->terminalNamed(agent.terminal)) {
            terminal->sendText(QLatin1StringView(kEscape));
        }
    });
    connect(panel, &AgentPanel::sendRequested, this, [this](const AgentSession& agent, const QString& text) {
        TerminalWidget* terminal = terminal_->terminalNamed(agent.terminal);
        if (terminal == nullptr || !terminal->submitText(text)) {
            QApplication::clipboard()->setText(text);
            statusBar()->showMessage(tr("%1 is not ready for text, so it was copied instead.").arg(agent.agent), kStatusMs);
        }
    });
}

void MainWindow::startAgentHere(const QString& prompt) {
    if (projectRoot_.isEmpty()) {
        statusBar()->showMessage(tr("Open a project first"), kStatusMs);
        return;
    }
    StartAgentDialog dialog(projectRoot_, projectRoot_, prompt, this);
    if (dialog.exec() == QDialog::Accepted) {
        startAgent(dialog.value());
    }
}

void MainWindow::copyClaudeStatusLine() {
    const QString helper = McpBridge::helperPath();
    if (helper.isEmpty()) {
        return;
    }
    const QString file = QDir(qEnvironmentVariable("CLAUDE_CONFIG_DIR", QDir::home().filePath(QStringLiteral(".claude")))).filePath(QStringLiteral("settings.json"));
    QFile settings(file);
    const QJsonObject current = settings.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(settings.readAll()).object().value("statusLine").toObject() : QJsonObject();
    const QByteArray json = QJsonDocument(QJsonObject{{"statusLine", claudeStatusLine(helper, current)}}).toJson(QJsonDocument::Indented);
    QApplication::clipboard()->setText(QString::fromUtf8(json));
    QMessageBox::information(this, tr("Claude Code's Limits"),
                             tr("Claude Code tells its status line how much of your plan is used. The setting that passes this on to the editor has been copied. "
                                "Put it in %1, in place of \"statusLine\" if there is one. Your own status line keeps working.")
                                 .arg(QDir::toNativeSeparators(file)));
}

void MainWindow::startAgent(const AgentRequest& request) {
    showBottomPanel(terminal_);
    runAgentSetup(request, 0);
}

void MainWindow::runAgentSetup(const AgentRequest& request, qsizetype step) {
    if (step >= request.setup.size()) {
        // 準備指令可能剛建立了虛擬環境 / The setup may have just created the virtual environment.
        updateTerminalContext();
        if (!request.command.isEmpty()) {
            launchAgent(request);
        }
        return;
    }
    const QString line = request.setup.at(step);
    TerminalWidget* terminal = terminal_->openCommand(QProcess::splitCommand(line), projectRoot_, terminal_->environment(), line);
    connect(terminal, &TerminalWidget::finished, this, [this, request, step, line, root = projectRoot_](int exitCode) {
        if (root != projectRoot_) {
            return;
        }
        if (exitCode == 0) {
            runAgentSetup(request, step + 1);
            return;
        }
        NotificationCenter::post(this, {.group = QLatin1StringView(kNotificationGroup),
                                        .type = NotificationType::Error,
                                        .title = tr("%1 failed").arg(line),
                                        .content = request.command.isEmpty() ? QString() : tr("The agent was not started."),
                                        .actions = {{tr("Continue Anyway"), [this, request, step, root] {
                                                         if (root == projectRoot_) {
                                                             runAgentSetup(request, step + 1);
                                                         }
                                                     }}},
                                        .sticky = true});
    });
}

void MainWindow::launchAgent(const AgentRequest& request) {
    struct Found {
        QStringList program;
        QString hooks;
    };
    auto* watcher = new QFutureWatcher<Found>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, root = projectRoot_] {
        watcher->deleteLater();
        if (root != projectRoot_) {
            return;
        }
        const Found found = watcher->result();
        const QString name = request.name.isEmpty() ? agentName(request.command) : request.name;
        const bool isElsewhere = !request.folder.isEmpty() && !belongsToProject(request.folder, projectRoot_);
        if (found.program.isEmpty()) {
            NotificationCenter::post(this, {.group = QLatin1StringView(kNotificationGroup),
                                            .type = NotificationType::Error,
                                            .title = tr("%1 was not found").arg(name),
                                            .content = tr("Install it, or enter the full path of its program. Batch files cannot be used."),
                                            .sticky = true});
            return;
        }
        terminal_->openCommand(found.program + agentArguments(request.command, request.prompt, found.hooks), request.folder.isEmpty() ? projectRoot_ : request.folder,
                               isElsewhere ? environmentFor(request.folder) : terminal_->environment(), name);
        showBottomPanel(terminal_);
    });
    watcher->setFuture(QtConcurrent::run([program = QProcess::splitCommand(request.command).value(0), environment = terminal_->environment(), root = projectRoot_,
                                          folder = QDir(configDirectory()).filePath(QStringLiteral("agent-hooks")), helper = McpBridge::helperPath()] {
        return Found{findAgentProgram(program, environment, root), helper.isEmpty() ? QString() : writeClaudeHooks(folder, helper)};
    }));
}

}  // namespace je
