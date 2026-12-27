#include "ui/AgentMonitor.h"

#include "core/LspTypes.h"
#include "core/WorkerPools.h"
#include "ui/Icons.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QLocale>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kSecondsPerMinute = 60;
constexpr int kMinutesPerHour = 60;
constexpr int kHoursPerDay = 24;

// 只用一條執行緒，寫入的順序才不會亂 / One thread only, so that writes keep their order.
QThreadPool* agentPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

const AgentSession* find(const QList<AgentSession>& agents, const QString& id) {
    const auto found = std::find_if(agents.cbegin(), agents.cend(), [&id](const AgentSession& each) { return each.id == id; });
    return found == agents.cend() ? nullptr : &*found;
}

}  // namespace

QIcon agentIcon(AgentSession::Phase phase) {
    const IconId id = phase == AgentSession::Phase::Waiting ? IconId::Bell : phase == AgentSession::Phase::Done ? IconId::Success : IconId::Clock;
    return icon(id, agentTone(phase));
}

IconTone agentTone(AgentSession::Phase phase) {
    return phase == AgentSession::Phase::Waiting ? IconTone::Warning : phase == AgentSession::Phase::Done ? IconTone::Success : IconTone::Accent;
}

QString agentText(const AgentSession& agent) {
    const QString name = agent.agent.isEmpty() ? AgentMonitor::tr("The agent") : agent.agent;
    switch (agent.phase) {
    case AgentSession::Phase::Waiting: return AgentMonitor::tr("%1 needs you").arg(name);
    case AgentSession::Phase::Done: return AgentMonitor::tr("%1 is done").arg(name);
    case AgentSession::Phase::Working: break;
    }
    return AgentMonitor::tr("%1 is working").arg(name);
}

QString timeAgo(const QDateTime& time) {
    const qint64 minutes = std::max<qint64>(time.secsTo(QDateTime::currentDateTimeUtc()), 0) / kSecondsPerMinute;
    if (minutes == 0) {
        return AgentMonitor::tr("just now");
    }
    if (minutes < kMinutesPerHour) {
        return AgentMonitor::tr("%1 min ago").arg(minutes);
    }
    const qint64 hours = minutes / kMinutesPerHour;
    return hours < kHoursPerDay ? AgentMonitor::tr("%1 h ago").arg(hours) : QLocale().toString(time.toLocalTime().date(), QLocale::ShortFormat);
}

AgentMonitor::AgentMonitor(QString folder, QFileSystemWatcher* watcher, QObject* parent) : QObject(parent), folder_(std::move(folder)), watcher_(watcher) {
    connect(watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
        if (pathKey(path) == pathKey(folder_)) {
            read();
        }
    });
    // 資料夾要先存在才能監看 / A folder has to exist before it can be watched.
    auto* created = new QFutureWatcher<bool>(this);
    connect(created, &QFutureWatcherBase::finished, this, [this, created] {
        created->deleteLater();
        if (created->result() && watcher_ != nullptr) {
            watcher_->addPath(folder_);
        }
        read();
    });
    created->setFuture(QtConcurrent::run(agentPool(), [path = folder_] { return QDir().mkpath(path); }));
}

void AgentMonitor::setProject(const QString& root) {
    if (root == root_) {
        return;
    }
    root_ = root;
    turns_.clear();
    settled_ = false;
    read();
}

void AgentMonitor::setDelays(int patienceMs, int shortTurnMs) {
    patienceMs_ = patienceMs;
    shortTurnMs_ = shortTurnMs;
}

void AgentMonitor::report(const AgentSession& agent) {
    QThreadPool* pool = agentPool();
    pool->start([folder = folder_, agent] { saveTerminalAgent(folder, agent); });
}

void AgentMonitor::forget(const QString& terminal) {
    QThreadPool* pool = agentPool();
    pool->start([folder = folder_, terminal] { forgetTerminalAgents(folder, terminal); });
}

QList<AgentSession> AgentMonitor::needYou() const {
    QList<AgentSession> here = everywhere_;
    here.removeIf([](const AgentSession& agent) { return agent.terminal.isEmpty(); });
    return agentsThatNeedYou(here, seen_);
}

void AgentMonitor::refreshThen(std::function<void()> action) {
    afterRead_.append(std::move(action));
    read();
}

std::optional<AgentSession> AgentMonitor::projectTurn(const QString& terminal, const QString& turn) const {
    if (!settled_ || turn.isEmpty()) {
        return {};
    }
    const auto sameTerminal = [&terminal](const AgentSession& agent) { return agent.terminal == terminal; };
    if (!terminal.isEmpty() && std::count_if(everywhere_.cbegin(), everywhere_.cend(), sameTerminal) != 1) {
        return {};
    }
    for (const auto& agent : agents_) {
        if (sameTerminal(agent) && agent.turn() == turn) {
            return agent;
        }
    }
    return {};
}

bool AgentMonitor::canReceive(const AgentSession& expected) const {
    if (expected.terminal.isEmpty() || expected.phase == AgentSession::Phase::Waiting) {
        return false;
    }
    const auto current = projectTurn(expected.terminal, expected.turn());
    return current && current->id == expected.id && current->phase == expected.phase
           && current->agent == expected.agent && current->folder == expected.folder;
}

bool AgentMonitor::isSeen(const AgentSession& agent) const {
    return agent.phase == AgentSession::Phase::Done && seen_.contains(agent.turn());
}

void AgentMonitor::markSeen(const QList<AgentSession>& agents) {
    QStringList turns;
    for (const AgentSession& agent : agents) {
        if (agent.phase == AgentSession::Phase::Done && !isSeen(agent)) {
            turns.append(agent.turn());
        }
    }
    if (turns.isEmpty()) {
        return;
    }
    seen_.append(turns);
    QThreadPool* pool = agentPool();
    pool->start([folder = folder_, turns] { addSeenTurns(folder, turns); });
    emit changed();
}

void AgentMonitor::read() {
    if (reading_) {
        refreshPending_ = true;
        return;
    }
    reading_ = true;
    auto* watcher = new QFutureWatcher<Reading>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = root_] {
        watcher->deleteLater();
        if (root == root_) {
            take(watcher->result());
        }
        reading_ = false;
        if (std::exchange(refreshPending_, false) || root != root_) {
            read();
            return;
        }
        const auto actions = std::exchange(afterRead_, {});
        for (const auto& action : actions) {
            action();
        }
    });
    watcher->setFuture(QtConcurrent::run(agentPool(), [folder = folder_, root = root_] {
        const QList<AgentSession> everywhere = readAgentSessions(folder);
        return Reading{everywhere, root.isEmpty() ? QList<AgentSession>() : agentsInProject(everywhere, root), readSeenTurns(folder)};
    }));
}

void AgentMonitor::take(const Reading& reading) {
    using Phase = AgentSession::Phase;
    const bool sawMore = std::any_of(reading.seen.cbegin(), reading.seen.cend(), [this](const QString& turn) { return !seen_.contains(turn); });
    if (reading.everywhere == everywhere_ && reading.agents == agents_ && !sawMore) {
        settled_ = true;
        return;
    }
    // 剛看過的可能還沒寫進檔案，所以只加不減 / What was just seen may not be in the file yet, so turns are only added.
    std::copy_if(reading.seen.cbegin(), reading.seen.cend(), std::back_inserter(seen_), [this](const QString& turn) { return !seen_.contains(turn); });
    const QList<AgentSession> before = std::exchange(agents_, reading.agents);
    everywhere_ = reading.everywhere;
    QList<AgentSession> finished;
    for (const AgentSession& agent : std::as_const(agents_)) {
        const AgentSession* old = find(before, agent.id);
        if (old != nullptr && old->phase == agent.phase) {
            continue;
        }
        if (agent.phase == Phase::Working && (old == nullptr || old->phase == Phase::Done)) {
            turns_.insert(agent.id, agent.since);
        } else if (agent.phase == Phase::Waiting && settled_) {
            announceWaiting(agent);
        } else if (agent.phase == Phase::Done && settled_ && turns_.contains(agent.id) && turns_.take(agent.id).msecsTo(agent.since) >= shortTurnMs_) {
            finished.append(agent);
        }
    }
    settled_ = true;
    emit changed();
    for (const AgentSession& agent : std::as_const(finished)) {
        emit attention(agent);
    }
}

void AgentMonitor::announceWaiting(const AgentSession& agent) {
    QTimer::singleShot(patienceMs_, this, [this, agent] {
        const AgentSession* now = find(agents_, agent.id);
        if (now != nullptr && now->phase == agent.phase && now->since == agent.since) {
            emit attention(*now);
        }
    });
}

}  // namespace je
