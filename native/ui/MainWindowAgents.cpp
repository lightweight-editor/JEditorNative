// MainWindow 的 AI 代理狀態：狀態列的按鈕、終端機分頁的標記、通知，以及給編輯器外的代理用的 hook。
// The AI agents part of MainWindow: the button in the status bar, the marks on terminal tabs, notifications, and the hooks for
// agents outside the editor.

#include "ui/MainWindow.h"

#include "core/AgentLaunch.h"
#include "core/AgentLimitWatch.h"
#include "core/Checkpoints.h"
#include "core/FileIndex.h"
#include "core/GitRepository.h"
#include "core/LaunchRequest.h"
#include "core/McpProtocol.h"
#include "core/ProjectRoot.h"
#include "core/Settings.h"
#include "core/WorktreeOverview.h"
#include "ui/AgentLaunchForm.h"
#include "ui/AgentLimitsView.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/AgentWorkflows.h"
#include "ui/AgentPanel.h"
#include "ui/AgentWatch.h"
#include "ui/GitIntegration.h"
#include "ui/McpBridge.h"
#include "ui/NotificationCenter.h"
#include "ui/ReviewPanel.h"
#include "ui/TestsPanel.h"
#include "ui/SharedDebug.h"
#include "ui/TerminalPanel.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"
#include "ui/WelcomePage.h"
#include "ui/TerminalWidget.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QJsonDocument>
#include <QFutureWatcher>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrentRun>

#include <algorithm>
#include <optional>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
// 等視窗出現之後再讀 / Read once the window is there.
constexpr int kFirstLimitsMs = 2000;
constexpr char kNotificationGroup[] = "Agents";
constexpr char kAgentsTool[] = "agents";
constexpr char kAgentsDock[] = "AgentsDock";
constexpr char kAgentsDockArea[] = "agentsDockArea";
constexpr char kAgentsFloating[] = "agentsFloating";
constexpr char kEscape[] = "\x1b";

ToolDock* agentDock(const QMainWindow& window) {
    return window.findChild<ToolDock*>(QLatin1StringView(kAgentsDock), Qt::FindDirectChildrenOnly);
}

void placeAgentDock(QMainWindow& window, ToolDock* dock, int area, bool floating) {
    if (area != Qt::LeftDockWidgetArea && area != Qt::RightDockWidgetArea &&
        area != Qt::TopDockWidgetArea && area != Qt::BottomDockWidgetArea) {
        return;
    }
    // 位置相同時保留原來的分頁群組 / Leave a matching tab group in place.
    if (window.dockWidgetArea(dock) != area) {
        window.addDockWidget(static_cast<Qt::DockWidgetArea>(area), dock);
    }
    if (dock->isFloating() != floating) {
        dock->setFloating(floating);
    }
}

void restoreAgentDock(QMainWindow& window, const QString& project) {
    auto* dock = agentDock(window);
    if (!dock || !dock->widget() || project.isEmpty()) {
        return;
    }
    // Qt 的版面由最後關閉的視窗儲存，可能屬於另一個專案。
    // Another project may have saved the shared Qt layout.
    const auto settings = openSettings();
    const QString group = projectGroup(project) + u'/';
    bool ok = false;
    const int area = settings->value(group + QLatin1StringView(kAgentsDockArea)).toInt(&ok);
    if (!ok) {
        // 舊版把代理移到編輯器分頁後，面板仍開著，空的浮動窗卻藏起來了。
        // An older editor tab left Agents open but its empty floating dock hidden.
        if (dock->isFloating() && !dock->isOpen() && settings->value(settings_keys::kAgentsOpen, true).toBool()) {
            dock->setFloating(false);
        }
        return;
    }
    placeAgentDock(window, dock, area, settings->value(group + QLatin1StringView(kAgentsFloating)).toBool());
}

void addAgentCopy(QMenu* menu, MainWindow* window, const QString& text) {
    QAction* copy = menu->addAction(icon(IconId::Copy), MainWindow::tr("The Clipboard"), window, [window, text] {
        QApplication::clipboard()->setText(text);
        window->statusBar()->showMessage(MainWindow::tr("The text was copied."), kStatusMs);
    });
    copy->setObjectName(QStringLiteral("copyForAgent"));
}

void pasteRefused(MainWindow* window, const QString& text) {
    const QString reason = MainWindow::tr("The agent is unavailable or waiting for an answer. Nothing was pasted.");
    window->statusBar()->showMessage(reason, kStatusMs);
    auto* menu = new QMenu(window);
    menu->setObjectName(QStringLiteral("agentPasteFailed"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addSection(reason);
    addAgentCopy(menu, window, text);
    menu->addAction(MainWindow::tr("Cancel"));
    menu->popup(QCursor::pos());
}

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
    connect(agentLimitStrip_, &AgentLimitStrip::clicked, this, [this] { showAgentPanel(); });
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
    QList<AgentSession> agents = agents_->agents();
    agents.removeIf([this](const AgentSession& agent) { return agents_->isSeen(agent); });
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
        reviewAgent(agent);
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
    showToolPanel(terminal_);
    terminal_->showTerminal(terminal);
    terminal->setFocus();
    const auto& all = agents_->everywhere();
    const auto inside = std::find_if(all.cbegin(), all.cend(), [&name](const AgentSession& agent) { return agent.terminal == name; });
    if (inside != all.cend() && agents_->projectTurn(name, inside->turn())) {
        agents_->markSeen({*inside});
    }
    return true;
}

void MainWindow::showTurnReview(const AgentSession& agent) {
    showReview();
    if (review_->isVisible()) {
        agents_->markSeen({agent});
    }
}

void MainWindow::reviewAgent(const AgentSession& agent) {
    if (!belongsToProject(agent.folder, projectRoot_)) {
        if (!agent.terminal.isEmpty() && agent.phase == AgentSession::Phase::Done && !agents_->isSeen(agent)) {
            goToAgent(agent, agent.turn());
        } else {
            reviewProject(findProjectRoot(agent.folder));
        }
        return;
    }
    if (agent.phase != AgentSession::Phase::Done) {
        showReview();
        return;
    }
    agents_->refreshThen([this, agent, project = projectRoot_] {
        if (project != projectRoot_) {
            return;
        }
        const auto current = agents_->projectTurn(agent.terminal, agent.turn());
        if (current && current->phase == AgentSession::Phase::Done && current->folder == agent.folder) {
            showTurnReview(*current);
            return;
        }
        const auto& listed = agentWatch_->agents();
        const bool scanned = std::any_of(listed.cbegin(), listed.cend(), [&agent](const ListedAgent& row) {
            return (row.pid > 0 || !row.distribution.isEmpty()) && row.session == agent;
        });
        if (!current && scanned) {
            showReview();
        }
    });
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
    const QString project = projectRoot_;
    for (const AgentSession& agent : std::as_const(here)) {
        QString label = tr("%1 — %2 — Terminal %3").arg(agentText(agent), QDir::toNativeSeparators(agent.folder), agent.terminal);
        QPointer<TerminalWidget> target = terminal_->terminalNamed(agent.terminal);
        menu->addAction(agentIcon(agent.phase), label.replace(u'&', QStringLiteral("&&")), this, [this, text, agent, target, project] {
            offerToAgent(text, projectRoot_ == project ? target.data() : nullptr, &agent);
        });
    }
    if (here.isEmpty()) {
        const QString label = text.size() <= kMaxAgentPrompt ? tr("Start an Agent…") : tr("Copy and Start an Agent…");
        QAction* start = menu->addAction(icon(IconId::Agent), label, this, [this, text, project] {
            projectRoot_ == project ? startAgentWith(text) : pasteRefused(this, text);
        });
        start->setObjectName(QStringLiteral("startAgentWithText"));
        start->setEnabled(!projectRoot_.isEmpty());
        // 也許是認不出來的代理 / It may be an agent that is not recognized.
        if (TerminalWidget* current = terminal_->currentTerminal()) {
            menu->addAction(icon(IconId::Terminal), tr("The Current Terminal"), this,
                            [this, text, project, target = QPointer<TerminalWidget>(current)] { offerToAgent(text, projectRoot_ == project ? target.data() : nullptr, nullptr); });
        }
        addAgentCopy(menu, this, text);
    }
    const QList<QAction*> actions = menu->actions();
    const auto first = std::find_if(actions.cbegin(), actions.cend(), [](const QAction* action) { return !action->isSeparator() && action->isEnabled(); });
    if (first != actions.cend()) {
        menu->setActiveAction(*first);
    }
    menu->popup(QCursor::pos());
}

void MainWindow::offerToAgent(const QString& text, TerminalWidget* terminal, const AgentSession* agent) {
    // hook 可能已經寫下核准要求，但監看通知還沒到 / A hook may have written an approval request before the file watcher fires.
    const auto expected = agent != nullptr ? std::optional(*agent) : std::nullopt;
    agents_->refreshThen([this, text, target = QPointer<TerminalWidget>(terminal), expected, project = projectRoot_] {
        if (target == nullptr || project != projectRoot_) {
            pasteRefused(this, text);
            return;
        }
        const auto& all = agents_->everywhere();
        const bool ready = expected ? terminal_->terminalNamed(expected->terminal) == target && agents_->canReceive(*expected)
                                    : terminal_->currentTerminal() == target && std::none_of(all.cbegin(), all.cend(), [&target](const AgentSession& each) {
                                          return each.terminal == target->name();
                                      });
        if (!ready || !target->offerText(text)) {
            pasteRefused(this, text);
            return;
        }
        showToolPanel(terminal_);
        terminal_->showTerminal(target);
        target->setFocus();
        statusBar()->showMessage(tr("The text is in the terminal. Add to it if you like, then press Enter to send it."), kStatusMs);
    });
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

void MainWindow::showAgentPanel(bool restorePosition) {
    auto* panel = findChild<AgentPanel*>();
    if (panel == nullptr) {
        panel = new AgentPanel(agents_, agentWatch_, agentLimits_, configDirectory(), this);
        toolWindows_->addPanel(QLatin1StringView(kAgentsTool), panel, tr("Agents"), [this, restorePosition] {
            if (restorePosition) {
                restoreAgentDock(*this, projectRoot_);
            }
        });
        panel->setProject(projectRoot_);
        connectAgentPanel(panel);
    }
    showToolPanel(panel);
}

void MainWindow::openAgentPanelAtStart() {
    const bool first = !std::exchange(agentPanelOffered_, true);
    auto* dock = agentDock(*this);
    if (dock) {
        restoreAgentDock(*this, projectRoot_);
    }
    // 保留 Qt 還原的作用中分頁 / Keep the tab selection that Qt restored.
    if (first && (!dock || !dock->isOpen()) && openSettings()->value(settings_keys::kAgentsOpen, true).toBool()) {
        showAgentPanel();
    }
}

void MainWindow::restoreTemporaryLayout(const QByteArray& layout, const QString& project) {
    auto* dock = agentDock(*this);
    if (!dock) {
        restoreState(layout);
        return;
    }
    // 歡迎畫面也能開啟代理。先保留目前位置，再套用即將開啟的專案所記的位置。
    // Agents can already be open on Welcome. Keep the current position unless the incoming project has its own.
    const auto area = dockWidgetArea(dock);
    const bool floating = dock->isFloating();
    dock->restorePlacement([&] {
        restoreState(layout);
        placeAgentDock(*this, dock, area, floating);
        restoreAgentDock(*this, project);
    });
}

void MainWindow::rememberAgentPanel() const {
    if (!agentPanelOffered_ || projectRoot_.isEmpty() || (welcome_ != nullptr && welcome_->isVisible())) {
        return;
    }
    auto* dock = agentDock(*this);
    const auto settings = openSettings();
    // 專注模式與放到最大只會暫時收起工具，仍要記住新位置。
    // Focus modes and maximized tools can hide a panel temporarily. Its position still matters.
    if (!hidesChrome() && layoutBeforeMaximize_.isEmpty()) {
        settings->setValue(settings_keys::kAgentsOpen, dock && (!dock->widget() || dock->isOpen()));
    }
    if (dock) {
        const QString group = projectGroup(projectRoot_) + u'/';
        settings->setValue(group + QLatin1StringView(kAgentsDockArea), static_cast<int>(dockWidgetArea(dock)));
        settings->setValue(group + QLatin1StringView(kAgentsFloating), dock->isFloating());
    }
}

AgentHandoffDialog* MainWindow::handoffDialog() {
    if (!handoff_) {
        handoff_ = new AgentHandoffDialog(agents_, terminal_, checkpoints_, comments_, tests_, this);
        handoff_->setBranchProvider([this] { return git_->repository()->status().branch; });
        handoff_->setUnsavedCheck([this] { return !unsavedNote().isEmpty(); });
        connect(handoff_, &AgentHandoffDialog::workflowRequested, this, &MainWindow::showAgentWorkflows);
        connect(handoff_, &AgentHandoffDialog::receiptsChanged, this, [this] {
            if (auto* agents = findChild<AgentPanel*>()) {
                agents->refreshHandoffs();
                agents->setTeamSummary(handoff_ ? handoff_->teamSummary() : QString());
            }
        });
        connect(handoff_, &AgentHandoffDialog::locationRequested, this,
                [this](const QString& path, int line) { openLocation(path, {line - 1, 0}); });
        connect(handoff_, &AgentHandoffDialog::compareRequested, git_, &GitIntegration::showWorktrees);
        connect(handoff_, &AgentHandoffDialog::testsRequested, this, [this] { showToolPanel(tests_); });
        connect(handoff_, &AgentHandoffDialog::reviewRequested, this, [this](const HandoffReceipt& receipt) {
            auto* panel = reviewPanel();
            panel->reviewHandoff(receipt.number, *receipt.point, receipt.activeComments(), receipt.confirmedTree, receipt.confirmedAt, receipt.scope);
            focusReview(panel);
        });
        connect(handoff_, &AgentHandoffDialog::pasted, this, [this](const QString& terminal) {
            showAgentTerminal(terminal);
            statusBar()->showMessage(tr("The text is in the terminal. Add to it if you like, then press Enter to send it."), kStatusMs);
        });
    }
    return handoff_;
}

void MainWindow::showAgentWorkflows() {
    if (projectRoot_.isEmpty() || !checkpoints_->hasProject()) {
        statusBar()->showMessage(tr("Open a project before using agent workflows."), kStatusMs);
        return;
    }
    if (!workflows_) {
        workflows_ = new AgentWorkflows(projectRoot_, configDirectory(), handoffDialog(), tests_, [this] {
            return WorkflowCheckContext{fileIndex_->layout(), runConfigs_, projectInterpreter(),
                                        remoteProjectHost().has_value(), !unsavedNote().isEmpty()};
        }, this);
        connect(workflows_, &AgentWorkflows::changed, this, [this] {
            if (auto* panel = findChild<AgentPanel*>()) panel->refreshHandoffs();
        });
        connect(workflows_, &AgentWorkflows::showTestsRequested, this, [this] { showToolPanel(tests_); });
        connect(workflows_, &AgentWorkflows::editConfigsRequested, this, &MainWindow::editRunConfigs);
        connect(workflows_, &AgentWorkflows::agentsRequested, this, [this] { showAgentPanel(); });
        connect(workflows_, &AgentWorkflows::worktreesRequested, git_, &GitIntegration::showWorktrees);
    }
    workflows_->display();
}

void MainWindow::connectAgentPanel(AgentPanel* panel) {
    panel->setCollaboration([this] {
        auto issues = handoff_ ? handoff_->collaborationIssues() : QList<CollaborationIssue>{};
        if (workflows_) issues.append(workflows_->issues());
        return issues;
    }, [this](const QString& key) {
        if (key.startsWith(QStringLiteral("workflow/"))) {
            if (workflows_) workflows_->openIssue(key);
            return;
        }
        if (handoff_) {
            handoff_->openCollaborationIssue(key);
        }
    });
    if (handoff_) {
        panel->setTeamSummary(handoff_->teamSummary());
    }
    panel->setHandoffLookup([this](const QString& terminal) {
        return handoff_ && terminal_->terminalNamed(terminal) ? handoff_->candidates(terminal) : QList<QPair<int, QString>>{};
    });
    connect(panel, &AgentPanel::handoffActivated, this, [this](const AgentSession& agent, int number, bool tests) {
        if (handoff_ && agents_->projectTurn(agent.terminal, agent.turn()) && terminal_->terminalNamed(agent.terminal)) {
            handoff_->openReceipt(number, tests);
        }
    });
    connect(panel, &AgentPanel::teamRequested, this, [this] { handoffDialog()->openTeam(); });
    connect(panel, &AgentPanel::transferRequested, this, [this] { handoffDialog()->openTransfer(); });
    connect(panel, &AgentPanel::handoffRequested, this, [this] { handoffDialog()->edit(); });
    connect(panel, &AgentPanel::workflowRequested, this, &MainWindow::showAgentWorkflows);
    connect(panel, &AgentPanel::recentRequested, this, [this](QMenu* menu, const QString& terminal) { handoffDialog()->fillRecent(menu, terminal); });
    connect(panel, &AgentPanel::startRequested, this, [this] { startAgentHere(); });
    connect(panel, &AgentPanel::worktreesRequested, git_, &GitIntegration::showWorktrees);
    connect(panel, &AgentPanel::resumeRequested, this, &MainWindow::resumeConversation);
    connect(panel, &AgentPanel::claudeLimitsRequested, this, &MainWindow::connectClaudeLimits);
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
        QPointer<TerminalWidget> target = terminal_->terminalNamed(agent.terminal);
        agents_->refreshThen([this, agent, text, target, project = projectRoot_] {
            if (project != projectRoot_ || !target || terminal_->terminalNamed(agent.terminal) != target ||
                !agents_->canReceive(agent) || !target->submitText(text)) {
                pasteRefused(this, text);
            }
        });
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

void MainWindow::connectClaudeLimits() {
    const QString helper = McpBridge::helperPath();
    if (helper.isEmpty()) {
        return;
    }
    const QString path = UsageFolders::ofThisComputer().claudeSettings;
    QFile settings(path);
    const QByteArray now = settings.open(QIODevice::ReadOnly) ? settings.readAll() : QByteArray();
    settings.close();
    const QFileInfo connected(claudeLimitsHelper(now));
    const bool isElsewhere = connected.isAbsolute() && connected != QFileInfo(helper);
    if (receivesClaudeLimits(now) && !isElsewhere) {
        QMessageBox::information(this, tr("Claude Code's Limits"),
                                 tr("Claude Code already passes its limits on to the editor. They arrive with its next answer, in any terminal."));
        return;
    }
    const QString question = isElsewhere
            ? tr("Claude Code passes its limits on through another copy of the editor, which stops working when that copy is moved or deleted:\n%1\n\n"
                 "Use this copy instead? Nothing else in %2 changes.").arg(QDir::toNativeSeparators(connected.filePath()), QDir::toNativeSeparators(path))
            : tr("Claude Code tells its status line how much of your plan is used. The editor can add itself to that line in %1.\n\n"
                 "Your own status line keeps working, and nothing else in the file changes.").arg(QDir::toNativeSeparators(path));
    QMessageBox box(QMessageBox::Question, tr("Claude Code's Limits"), question, QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("claudeLimitsSetup"));
    const QAbstractButton* connects = box.addButton(tr("Connect"), QMessageBox::AcceptRole);
    const QAbstractButton* copies = box.addButton(tr("Copy the Setting"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == connects) {
        writeClaudeSettings(path, helper);
    } else if (box.clickedButton() == copies) {
        const QJsonObject current = QJsonDocument::fromJson(now).object().value("statusLine").toObject();
        QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(QJsonObject{{"statusLine", claudeStatusLine(helper, current)}}).toJson(QJsonDocument::Indented)));
    }
}

void MainWindow::writeClaudeSettings(const QString& path, const QString& helper) {
    // 對話框開著時檔案可能被改過，所以重讀 / The file may have changed while the dialog was open, so it is read again.
    QFile current(path);
    if (current.exists() && !current.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Claude Code's Limits"), tr("%1 could not be read: %2").arg(QDir::toNativeSeparators(path), current.errorString()));
        return;
    }
    const std::optional<QByteArray> connected = je::connectClaudeLimits(current.isOpen() ? current.readAll() : QByteArray(), helper);
    current.close();
    if (!connected) {
        QMessageBox::warning(this, tr("Claude Code's Limits"), tr("%1 is not valid JSON, so nothing was changed.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    QSaveFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly) || file.write(*connected) != connected->size() || !file.commit()) {
        QMessageBox::warning(this, tr("Claude Code's Limits"), tr("%1 could not be saved: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return;
    }
    statusBar()->showMessage(tr("Connected. The limits arrive with Claude Code's next answer."), kStatusMs);
    agentLimits_->refresh();
}

void MainWindow::startAgent(const AgentRequest& request) {
    showToolPanel(terminal_);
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
        showToolPanel(terminal_);
    });
    watcher->setFuture(QtConcurrent::run([program = QProcess::splitCommand(request.command).value(0), environment = terminal_->environment(), root = projectRoot_,
                                          folder = QDir(configDirectory()).filePath(QStringLiteral("agent-hooks")), helper = McpBridge::helperPath()] {
        return Found{findAgentProgram(program, environment, root), helper.isEmpty() ? QString() : writeClaudeHooks(folder, helper)};
    }));
}

}  // namespace je
