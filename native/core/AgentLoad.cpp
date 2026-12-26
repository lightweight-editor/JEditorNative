#include "core/AgentLoad.h"

#include "core/RunningAgents.h"

#include <QDateTime>
#include <QHash>
#include <QProcess>
#include <QSet>

#include <utility>

namespace je {

namespace {

/// 代理一啟動就會帶起它的輔助程式；叫它做的事還來不及開始 / An agent brings up its helpers right away, before anything it is told to do can begin.
constexpr qint64 kHelperMs = 5000;
/// 有的系統只記到秒 / Some systems only keep whole seconds.
constexpr qint64 kClockSlackMs = 1500;
/// 代理會不時執行很快就結束的指令，例如 git status / Agents now and then run commands that end at once, such as git status.
constexpr qint64 kPassingMs = 2000;
constexpr int kMaxProcesses = 500;
constexpr int kMaxProgramChars = 120;

struct Started {
    ProcessInfo process;
    ProcessUse use;
    qint64 parent = 0;
};

/// Windows 替每個主控台程式開的，不是誰啟動的 / Opened by Windows for each console program, not started by anybody.
bool isConsoleHost(const QString& name) {
    return name.compare(u"conhost.exe", Qt::CaseInsensitive) == 0 || name.compare(u"OpenConsole.exe", Qt::CaseInsensitive) == 0;
}

/// 它啟動的所有程式，上層一定在前 / Everything it started, each after its parent.
QList<Started> startedWithin(qint64 pid, const QDateTime& since, const ProcessChildren& children) {
    QList<Started> all;
    QSet<qint64> seen{pid};
    const auto add = [&](qint64 parent, const QDateTime& parentSince) {
        for (const ProcessInfo& child : children.values(parent)) {
            const ProcessUse use = processUse(child.pid);
            // 上層結束後編號會重用；比「上層」還早啟動的不是它的 / Numbers are used again after a parent ended. One that began before its "parent" is not its child.
            if (!seen.contains(child.pid) && use.started.isValid() && use.started.addMSecs(kClockSlackMs) >= parentSince) {
                seen.insert(child.pid);
                all.append({child, use, parent});
            }
        }
    };
    add(pid, since);
    for (qsizetype next = 0; next < all.size() && all.size() < kMaxProcesses; ++next) {
        add(all.at(next).process.pid, QDateTime(all.at(next).use.started));
    }
    return all;
}

/// 最底下那些；只負責啟動別的程式的（例如殼層）不必說 / The lowest ones. A layer that only starts another program, such as a shell, need not be named.
QList<qint64> lowest(const QList<Started>& programs) {
    QSet<qint64> parents;
    for (const Started& each : programs) {
        parents.insert(each.parent);
    }
    QList<qint64> found;
    for (const Started& each : programs) {
        if (!parents.contains(each.process.pid)) {
            found.append(each.process.pid);
        }
    }
    return found;
}

QList<Started> startedLater(const ProcessInfo& agent, const ProcessChildren& children) {
    const QDateTime since = processUse(agent.pid).started;
    const QString name = agentOfProcess(agent.name, processCommandLine(agent.pid));
    const QDateTime recently = QDateTime::currentDateTimeUtc().addMSecs(-kPassingMs);
    // npm 裝的代理由 node 啟動真正的程式，有的代理用到時才再啟動一份自己，都還是代理 / An agent from npm is node starting the real program, and some
    // agents start another copy of themselves when they need it. All of those are still the agent.
    QSet<qint64> agents{agent.pid};
    QSet<qint64> programs;
    QList<Started> later;
    for (const Started& each : since.isValid() ? startedWithin(agent.pid, since, children) : QList<Started>()) {
        const qint64 pid = each.process.pid;
        if (isConsoleHost(each.process.name) || (!programs.contains(each.parent) && !agents.contains(each.parent))) {
            continue;
        }
        if (agents.contains(each.parent)) {
            if (!name.isEmpty() && agentOfProcess(each.process.name, processCommandLine(pid)) == name) {
                agents.insert(pid);
                continue;
            }
            if (each.use.started <= since.addMSecs(kHelperMs)) {
                continue;
            }
        }
        programs.insert(pid);
        if (each.use.started <= recently) {
            later.append(each);
        }
    }
    return later;
}

QString programText(const ProcessInfo& process) {
    QStringList arguments = QProcess::splitCommand(processCommandLine(process.pid));
    if (arguments.isEmpty()) {
        return process.name;
    }
    arguments.first() = arguments.constFirst().section(u'/', -1).section(u'\\', -1);
    const QString text = arguments.join(u' ').simplified();
    return text.size() > kMaxProgramChars ? text.first(kMaxProgramChars) + u'…' : text;
}

}  // namespace

ProcessChildren childrenOf(const QList<ProcessInfo>& processes) {
    ProcessChildren children;
    children.reserve(processes.size());
    for (const ProcessInfo& process : processes) {
        children.insert(process.parent, process);
    }
    return children;
}

qint64 memoryWith(qint64 pid, const ProcessChildren& children) {
    const ProcessUse own = processUse(pid);
    qint64 memory = own.memory;
    for (const Started& each : own.started.isValid() ? startedWithin(pid, own.started, children) : QList<Started>()) {
        memory += each.use.memory;
    }
    return memory;
}

QStringList programsBesideAgent(qint64 agent, qint64 terminal) {
    QHash<qint64, ProcessInfo> all;
    const QList<ProcessInfo> processes = allProcesses();
    for (const ProcessInfo& process : processes) {
        all.insert(process.pid, process);
    }
    const ProcessChildren children = childrenOf(processes);
    QList<qint64> found = lowest(startedLater(all.value(agent), children));
    // 從代理往上到終端機，每一層另外啟動的也會跟著結束 / Going up from the agent to the terminal, what each layer started besides would end as well.
    QSet<qint64> seen{agent};
    for (qint64 below = agent; below != terminal && all.contains(below) && !seen.contains(all.value(below).parent);) {
        const qint64 at = all.value(below).parent;
        seen.insert(at);
        QList<Started> besides = startedWithin(at, processUse(at).started, children);
        QSet<qint64> path{below};
        besides.removeIf([&path](const Started& each) {
            const bool isAgentSide = path.contains(each.process.pid) || path.contains(each.parent);
            if (isAgentSide) {
                path.insert(each.process.pid);
            }
            return isAgentSide || isConsoleHost(each.process.name);
        });
        found.append(lowest(besides));
        below = at;
    }
    QStringList programs;
    for (const qint64 pid : std::as_const(found)) {
        programs.append(programText(all.value(pid)));
    }
    return programs;
}

}  // namespace je
