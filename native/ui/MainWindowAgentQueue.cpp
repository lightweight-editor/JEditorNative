#include "ui/MainWindow.h"

#include "core/GitRepository.h"
#include "core/LaunchRequest.h"
#include "core/LspTypes.h"
#include "core/Settings.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentWatch.h"
#include "ui/GitIntegration.h"
#include "ui/QuickOpenDialog.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QStatusBar>
#include <QtConcurrentRun>

#include <algorithm>

// 依序走過需要人的代理，以及在「隨處搜尋」裡找代理與工作樹
// Going through the agents that need somebody, and finding agents and worktrees in Search Everywhere
namespace je {

namespace {

constexpr int kStatusMs = 8000;

}  // namespace

void MainWindow::bringToFront() {
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

void MainWindow::goToNextAgent() {
    const QList<AgentSession> queue = agents_->needYou();
    // 已經在它面前時，要的是下一個 / In front of one already, the next is what is wanted.
    const auto inFront = std::find_if(queue.cbegin(), queue.cend(), [this](const AgentSession& agent) {
        const TerminalWidget* terminal = terminal_->terminalNamed(agent.terminal);
        return terminal != nullptr && terminal->hasFocus();
    });
    const std::optional<AgentSession> next = nextAgent(queue, inFront == queue.cend() ? lastAgent_ : inFront->turn());
    if (!next) {
        statusBar()->showMessage(tr("No agent in the editor's terminals needs you"), kStatusMs);
        return;
    }
    goToAgent(*next);
}

void MainWindow::goToAgent(const AgentSession& agent, const QString& turn) {
    if (arriveAtAgent(agent.terminal, turn)) {
        return;
    }
    // 可能在另一個行程的視窗；等它回應時不能卡住畫面 / It may be in a window of another process, and waiting for that must not block this one.
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, name = agent.agent] {
        watcher->deleteLater();
        if (!watcher->result()) {
            statusBar()->showMessage(tr("%1 runs in the terminal of another editor window").arg(name), kStatusMs);
        }
    });
    const LaunchRequest request{.path = agent.folder, .terminal = agent.terminal, .turn = turn};
    watcher->setFuture(QtConcurrent::run([request, instances = QDir(configDirectory()).filePath(QStringLiteral("instances"))] {
        return ProjectInstance::handOver(instances, request);
    }));
}

bool MainWindow::arriveAtAgent(const QString& terminal, const QString& turn) {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<MainWindow*>(widget);
        if (window == nullptr || window->terminal_->terminalNamed(terminal) == nullptr) {
            continue;
        }
        const QList<AgentSession> all = turn.isEmpty() ? window->agents_->everywhere() : window->agents_->needYou();
        const auto agent = std::find_if(all.cbegin(), all.cend(), [&](const AgentSession& each) {
            return each.terminal == terminal && (turn.isEmpty() || each.turn() == turn);
        });
        // 回合可能在跨行程交接時結束。吃掉過期的要求，不要切換視窗或開啟專案。
        // A turn may have ended during handover. Consume a stale request without switching windows or opening a project.
        if (!turn.isEmpty() && agent == all.cend()) {
            return true;
        }
        window->bringToFront();
        if (agent == all.cend()) {
            return window->showAgentTerminal(terminal);
        }
        const AgentSession found = *agent;
        // 所有視窗接著的是同一個，在哪裡再按都會往下走 / Every window goes on from the same one, wherever the key is pressed next.
        window->lastAgent_ = found.turn();
        if (found.phase == AgentSession::Phase::Done && !turn.isEmpty()) {
            window->reviewAgent(found);
        } else if (found.phase == AgentSession::Phase::Done && belongsToProject(found.folder, window->projectRoot_)) {
            window->showReview();
        } else {
            window->showAgentTerminal(terminal);
        }
        return true;
    }
    return false;
}

QList<QuickItem> MainWindow::placesToGo() {
    QList<ListedAgent> agents = agentWatch_->agents();
    if (!agentWatch_->hasLooked()) {
        for (const AgentSession& agent : agents_->everywhere()) {
            agents.append({.session = agent});
        }
    }
    QList<QuickItem> items;
    for (const ListedAgent& agent : std::as_const(agents)) {
        const AgentSession& session = agent.session;
        const QString folder = QFileInfo(session.folder).fileName();
        const QString state = agent.knowsPhase ? agentText(session) : tr("%1 is running").arg(session.agent);
        const std::function<void()> go = [this, session] { session.terminal.isEmpty() ? reviewAgent(session) : goToAgent(session); };
        items.append({folder.isEmpty() ? session.agent : session.agent + QStringLiteral(" · ") + folder,
                      agent.title.isEmpty() ? state : state + QStringLiteral(" · ") + agent.title, QVariant::fromValue(go), false, IconId::Agent});
    }
    for (const GitWorktree& worktree : std::as_const(worktrees_)) {
        if (worktree.missing || worktree.bare || pathKey(worktree.path) == pathKey(projectRoot_)) {
            continue;
        }
        const std::function<void()> go = [this, path = worktree.path] { projectWindow(path); };
        items.append({worktree.branch.isEmpty() ? QFileInfo(worktree.path).fileName() : worktree.branch, QDir::toNativeSeparators(worktree.path),
                      QVariant::fromValue(go), false, IconId::Branch});
    }
    return items;
}

void MainWindow::findPlacesToGo(QObject* context, const std::function<void()>& found) {
    connect(agentWatch_, &AgentWatch::scanned, context, found, Qt::SingleShotConnection);
    agentWatch_->scan();
    if (projectRoot_.isEmpty()) {
        worktrees_.clear();
        return;
    }
    git_->repository()->run(worktreeListArguments(), GitRepository::Lane::Read, context, [this, root = projectRoot_, found](bool ok, const QByteArray& output, const QString&) {
        if (root == projectRoot_) {
            worktrees_ = ok ? parseWorktrees(output) : QList<GitWorktree>();
            found();
        }
    });
}

}  // namespace je
