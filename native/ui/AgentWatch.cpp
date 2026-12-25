#include "ui/AgentWatch.h"

#include "core/WorkerPools.h"
#include "ui/AgentMonitor.h"

#include <QFutureWatcher>
#include <QTimer>
#include <QWidget>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

QThreadPool* scanPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

}  // namespace

AgentWatch::AgentWatch(AgentMonitor* monitor, Terminals terminals, QWidget* window)
    : QObject(window), monitor_(monitor), terminals_(std::move(terminals)), scanner_(std::make_shared<AgentScanner>(UsageFolders::ofThisComputer())),
      timer_(new QTimer(this)) {
    timer_->setInterval(kScanMs);
    connect(timer_, &QTimer::timeout, this, [this, window] {
        if (!window->isMinimized()) {
            scan();
        }
    });
    connect(monitor_, &AgentMonitor::changed, this, [this] {
        if (watched_ || hasAgentHere() || !agentsHere().isEmpty()) {
            scan();
        }
    });
}

void AgentWatch::setProject(const QString& root) {
    project_ = root;
    if (watched_) {
        scan();
    }
}

void AgentWatch::setWatched(bool watched) {
    watched_ = watched;
    if (!watched) {
        timer_->stop();
        return;
    }
    timer_->start();
    scan();
}

bool AgentWatch::hasAgentHere() const {
    const QList<QString> here = terminals_().values();
    const QList<AgentSession>& all = monitor_->everywhere();
    return std::any_of(all.cbegin(), all.cend(), [&here](const AgentSession& agent) { return here.contains(agent.terminal); });
}

void AgentWatch::scan() {
    if (scanning_) {
        again_ = true;
        return;
    }
    scanning_ = true;
    auto* watcher = new QFutureWatcher<QList<ListedAgent>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        scanning_ = false;
        looked_ = true;
        agents_ = watcher->result();
        emit scanned();
        if (std::exchange(again_, false)) {
            scan();
        }
    });
    watcher->setFuture(QtConcurrent::run(scanPool(), [scanner = scanner_, known = monitor_->everywhere(), terminals = terminals_(), root = project_] {
        return listAgents(known, scanner->scan(), terminals, root);
    }));
}

bool AgentWatch::isHere(const AgentSession& agent) const {
    return !agent.terminal.isEmpty() && terminals_().values().contains(agent.terminal);
}

bool AgentWatch::isSeen(const AgentSession& agent) const {
    return monitor_->isSeen(agent);
}

QList<ListedAgent> AgentWatch::agentsHere() const {
    QList<ListedAgent> here = agents_;
    here.removeIf([this](const ListedAgent& agent) { return agent.conversation.isEmpty() || !isHere(agent.session); });
    return here;
}

}  // namespace je
