#include "core/RunningAgents.h"

#include "core/LaunchRequest.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <tuple>
#include <utility>

namespace je {

namespace {

using Phase = AgentSession::Phase;

constexpr qint64 kMaxSessionBytes = 64 * 1024;
// 第一行帶著代理的整份指示 / The first line carries the agent's complete instructions.
constexpr qint64 kMaxFirstLine = 1024 * 1024;
constexpr qint64 kTailBytes = 256 * 1024;
constexpr qsizetype kHeadBytes = 300;
constexpr int kMaxAncestors = 32;
// 登記的時間與系統記的啟動時間有落差 / The registered time and the system's start time differ a little.
constexpr qint64 kStartSlackMs = 10000;

struct AgentProcess {
    const char* agent;
    const char* command;
    /// 由 node 或 Python 執行時，命令列裡會有這一段 / Part of the command line when node or Python runs it.
    const char* package;
};
// Claude Code 不在這裡：它的子程序也叫 claude，要看它自己登記的工作階段
// Claude Code is missing on purpose: its helpers are called claude as well, so its own list of sessions is used.
constexpr std::array kAgents{
    AgentProcess{"Codex", "codex", "@openai/codex"},
    AgentProcess{"Gemini CLI", "gemini", "@google/gemini-cli"},
    AgentProcess{"Copilot CLI", "copilot", "@github/copilot"},
    AgentProcess{"Cursor CLI", "cursor-agent", "/cursor-agent/"},
    AgentProcess{"OpenCode", "opencode", "/opencode-ai/"},
    AgentProcess{"Qwen Code", "qwen", "@qwen-code/qwen-code"},
    AgentProcess{"Aider", "aider", "/aider/"},
};
// Linux 上的 node 把主執行緒改名為 MainThread / On Linux node names its main thread MainThread.
constexpr std::array kInterpreters{"node", "bun", "deno", "python", "mainthread"};
// 這些子命令是給別的程式用的，沒有人在和它對話 / These subcommands serve another program, and nobody talks to them.
constexpr std::array kServing{"app-server", "exec-server", "mcp-server", "sandbox"};

QString programName(const QString& path) {
    const QString name = path.section(u'/', -1).toLower();
    for (const char* ending : {".exe", ".js", ".mjs", ".cjs", ".py"}) {
        if (name.endsWith(QLatin1StringView(ending))) {
            return name.chopped(static_cast<qsizetype>(qstrlen(ending)));
        }
    }
    return name;
}

bool isInterpreter(const QString& name) {
    return std::any_of(kInterpreters.cbegin(), kInterpreters.cend(), [&name](const char* each) { return name.startsWith(QLatin1StringView(each)); });
}

QList<qint64> lineageOf(qint64 pid, const QHash<qint64, qint64>& parents) {
    QList<qint64> lineage{pid};
    // 上層結束後編號可能被重用，形成迴圈 / The number of a parent that ended may be used again, which can form a loop.
    for (qint64 next = parents.value(pid); next > 0 && lineage.size() < kMaxAncestors && !lineage.contains(next); next = parents.value(next)) {
        lineage.append(next);
    }
    return lineage;
}

QJsonObject readJson(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.size() <= kMaxSessionBytes ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QString sessionFolder(const UsageFolders& folders) {
    return QFileInfo(folders.claude).dir().filePath(QStringLiteral("sessions"));
}

std::optional<Phase> claudePhase(const QString& status) {
    if (status == u"busy") {
        return Phase::Working;
    }
    return status == u"idle" ? std::optional(Phase::Done) : status == u"waiting" ? std::optional(Phase::Waiting) : std::nullopt;
}

/// 紀錄的結尾看得出這一輪結束了沒有；找不到就是很長的一輪還沒結束
/// The end of the log tells whether the turn is over. Without a sign, a long turn is still going on.
std::pair<Phase, QDateTime> codexPhase(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(std::max<qint64>(file.size() - kTailBytes, 0))) {
        return {Phase::Done, {}};
    }
    const QByteArray tail = file.readAll();
    for (qsizetype end = tail.size(); end > 0;) {
        const qsizetype start = tail.lastIndexOf('\n', end - 1) + 1;
        const QByteArrayView line = QByteArrayView(tail).sliced(start, end - start);
        const QByteArrayView head = line.first(std::min(line.size(), kHeadBytes));
        const bool started = head.contains("\"task_started\"");
        if (head.contains("\"event_msg\"") && (started || head.contains("\"task_complete\"") || head.contains("\"turn_aborted\""))) {
            const QString time = QJsonDocument::fromJson(line.toByteArray()).object().value("timestamp").toString();
            return {started ? Phase::Working : Phase::Done, QDateTime::fromString(time, Qt::ISODateWithMs)};
        }
        end = start - 1;
    }
    return {file.size() > kTailBytes ? Phase::Working : Phase::Done, {}};
}

bool isInTerminalOf(const RunningAgent& agent, const AgentSession& session, const QHash<qint64, QString>& terminals) {
    for (const qint64 process : agent.lineage) {
        if (const auto terminal = terminals.constFind(process); terminal != terminals.cend()) {
            return *terminal == session.terminal;
        }
    }
    // 別的編輯器視窗的終端機：名稱以那個編輯器的程序編號開頭 / Another editor's terminal, whose name begins with that editor's process.
    return agent.lineage.contains(session.terminal.section(u'-', 0, 0).toLongLong()) && pathKey(agent.folder) == pathKey(session.folder);
}

void join(ListedAgent& row, const RunningAgent& agent) {
    AgentSession& session = row.session;
    // 代理自己的 hook 最準；它漏掉結尾時，以後來的紀錄為準
    // An agent's own hooks are the most exact. When they missed the end, what was written later counts.
    const bool isNewer = agent.phase && *agent.phase != Phase::Working && agent.since > session.since;
    if (agent.phase && (!session.reportsItself() || isNewer) && *agent.phase != session.phase) {
        session.phase = *agent.phase;
        session.since = agent.since;
        session.message = agent.message;
    }
    if (!session.reportsItself()) {
        session.agent = agent.agent;
        session.folder = agent.folder.isEmpty() ? session.folder : agent.folder;
        session.id = agent.phase && !agent.conversation.isEmpty() ? agent.conversation : session.id;
    }
    row.conversation = agent.conversation;
    row.title = agent.title;
}

ListedAgent rowFor(const RunningAgent& agent) {
    const QString id = agent.conversation.isEmpty() ? QStringLiteral("process:%1").arg(agent.pid) : agent.conversation;
    return {{id, agent.agent, agent.folder, {}, agent.phase.value_or(Phase::Working), agent.message, agent.since}, agent.phase.has_value(), agent.conversation, agent.title};
}

}  // namespace

QString agentOfProcess(const QString& name, const QString& commandLine) {
    QStringList arguments = QProcess::splitCommand(commandLine);
    for (QString& argument : arguments) {
        argument.replace(u'\\', u'/');
    }
    const QString program = programName(name);
    const bool runsScript = isInterpreter(program);
    // macOS 的 Python 自己就放在 Python.app 裡，所以執行腳本的不看 / Python on macOS lives in Python.app itself, so interpreters are left out.
    const QString path = arguments.value(0);
    if (!runsScript && (path.contains(u"/WindowsApps/", Qt::CaseInsensitive) || path.contains(u".app/Contents/"))) {
        return {};
    }
    const auto script = runsScript ? std::find_if(arguments.cbegin() + std::min<qsizetype>(arguments.size(), 1), arguments.cend(),
                                                              [](const QString& each) { return !each.startsWith(u'-'); })
                                               : arguments.cend();
    const auto found = std::find_if(kAgents.cbegin(), kAgents.cend(), [&](const AgentProcess& agent) {
        const QLatin1StringView command(agent.command);
        return program == command || (script != arguments.cend() && (programName(*script) == command || script->contains(QLatin1StringView(agent.package))));
    });
    const bool serves = std::any_of(kServing.cbegin(), kServing.cend(), [&arguments](const char* each) { return arguments.contains(QLatin1StringView(each)); });
    return found == kAgents.cend() || serves ? QString() : QString::fromLatin1(found->agent);
}

void AgentScanner::listProcesses() {
    listedAt_ = QDateTime::currentDateTimeUtc();
    const QList<ProcessInfo> processes = allProcesses();
    parents_.clear();
    for (const ProcessInfo& process : processes) {
        parents_.insert(process.pid, process.parent);
    }
    others_ = otherAgents(processes);
    listed_.start();
}

AgentScan AgentScanner::scan() {
    if (!listed_.isValid() || listed_.hasExpired(kListMs)) {
        listProcesses();
    }
    AgentScan scan;
    scan.knowsEveryClaude = !folders_.claude.isEmpty() && QFileInfo::exists(sessionFolder(folders_));
    scan.agents = claudeSessions();
    // 結束的不等下一次列出 / Those that ended do not wait for the next listing.
    others_.removeIf([](const RunningAgent& agent) { return !processOrigin(agent.pid).started.isValid(); });
    QList<RunningAgent> others = others_;
    matchCodex(others);
    scan.agents.append(others);
    return scan;
}

QList<RunningAgent> AgentScanner::otherAgents(const QList<ProcessInfo>& processes) {
    const QHash<qint64, Seen> before = std::exchange(seen_, {});
    QList<RunningAgent> agents;
    // 認得的代理裡，誰啟動了誰 / Among the recognized agents, which one started which.
    QHash<qint64, qint64> startedBy;
    for (const ProcessInfo& process : processes) {
        const QString program = programName(process.name);
        if (!isInterpreter(program) && std::none_of(kAgents.cbegin(), kAgents.cend(), [&program](const AgentProcess& agent) { return program == QLatin1StringView(agent.command); })) {
            continue;
        }
        Seen seen = before.value(process.pid);
        if (seen.name != process.name || seen.parent != process.parent) {
            seen = {process.name, process.parent, agentOfProcess(process.name, processCommandLine(process.pid))};
        }
        seen_.insert(process.pid, seen);
        if (!seen.agent.isEmpty()) {
            startedBy.insert(process.parent, process.pid);
            agents.append({.pid = process.pid, .agent = seen.agent, .lineage = lineageOf(process.pid, parents_)});
        }
    }
    // npm 裝的代理由 node 啟動真正的程式，兩個都認得出來，只算上面那個 / An agent from npm is node starting the real program. Both are
    // recognized, and only the upper one counts.
    const QList<RunningAgent> all = agents;
    agents.removeIf([&all](const RunningAgent& agent) {
        return std::any_of(all.cbegin(), all.cend(), [&agent](const RunningAgent& each) { return each.pid != agent.pid && agent.lineage.contains(each.pid); });
    });
    for (RunningAgent& agent : agents) {
        // 有的啟動器會先換掉自己的資料夾，真正的程式才在對的地方 / Some launchers leave their folder first, and only the real program is in the right one.
        qint64 real = agent.pid;
        for (int depth = 0; depth < kMaxAncestors && startedBy.contains(real); ++depth) {
            real = startedBy.value(real);
        }
        const ProcessOrigin origin = processOrigin(real);
        agent.folder = origin.folder;
        agent.since = origin.started;
    }
    return agents;
}

QList<RunningAgent> AgentScanner::claudeSessions() {
    QList<RunningAgent> agents;
    const QDir folder(sessionFolder(folders_));
    const QStringList files = folders_.claude.isEmpty() ? QStringList() : folder.entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const QString& name : files) {
        const QJsonObject json = readJson(folder.filePath(name));
        const qint64 pid = json.value("pid").toInteger();
        const qint64 registered = json.value("startedAt").toInteger();
        const QDateTime started = pid > 0 ? processOrigin(pid).started : QDateTime();
        // 直接關掉的會留下檔案，編號之後可能給了別的程式 / A killed one leaves its file, and its number may belong to another program by now.
        if (json.value("sessionId").toString().isEmpty() || !started.isValid() || started.toMSecsSinceEpoch() > registered + kStartSlackMs) {
            continue;
        }
        // 編號很快就會重用，所以也看它是不是列出之後才啟動的 / Numbers are used again quickly, so whether it started after the listing counts as well.
        if (!parents_.contains(pid) || started > listedAt_) {
            listProcesses();
        }
        const qint64 changed = json.value("statusUpdatedAt").toInteger(registered);
        agents.append({pid, QLatin1StringView(kClaudeCode), QDir::cleanPath(json.value("cwd").toString()), json.value("sessionId").toString(),
                       json.value("name").toString().simplified(), claudePhase(json.value("status").toString()), json.value("waitingFor").toString().simplified(),
                       QDateTime::fromMSecsSinceEpoch(changed, QTimeZone::UTC), lineageOf(pid, parents_)});
    }
    return agents;
}

AgentScanner::CodexLog& AgentScanner::codexLog(const UsageSource& source) {
    const auto known = codexLogs_.find(source.path);
    if (known != codexLogs_.end()) {
        return *known;
    }
    CodexLog log;
    QFile file(source.path);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject start = QJsonDocument::fromJson(file.readLine(kMaxFirstLine)).object().value("payload").toObject();
        log.conversation = start.value("id").toString();
        log.folder = pathKey(start.value("cwd").toString());
        log.isChild = !start.value("parent_thread_id").toString().isEmpty();
    }
    return *codexLogs_.insert(source.path, log);
}

void AgentScanner::matchCodex(QList<RunningAgent>& agents) {
    if (std::none_of(agents.cbegin(), agents.cend(), [](const RunningAgent& agent) { return agent.agent == QLatin1StringView(kCodex); })) {
        return;
    }
    QList<UsageSource> logs = findUsageSources({{}, folders_.codex});
    std::sort(logs.begin(), logs.end(), [](const UsageSource& a, const UsageSource& b) { return a.modified > b.modified; });
    QSet<QString> taken;
    for (RunningAgent& agent : agents) {
        if (agent.agent != QLatin1StringView(kCodex) || agent.folder.isEmpty() || !agent.since.isValid()) {
            continue;
        }
        // 同一個資料夾裡最近寫過、還沒有主人的紀錄 / The log of this folder that was written last and belongs to nobody yet.
        for (const UsageSource& source : std::as_const(logs)) {
            if (source.modified < agent.since.toMSecsSinceEpoch()) {
                break;
            }
            CodexLog& log = codexLog(source);
            if (log.isChild || log.conversation.isEmpty() || log.folder != pathKey(agent.folder) || taken.contains(source.path)) {
                continue;
            }
            if (log.modified != source.modified) {
                std::tie(log.phase, log.since) = codexPhase(source.path);
                log.modified = source.modified;
            }
            taken.insert(source.path);
            agent.conversation = log.conversation;
            agent.phase = log.phase;
            agent.since = log.since.isValid() ? log.since : QDateTime::fromMSecsSinceEpoch(source.modified, QTimeZone::UTC);
            break;
        }
    }
}

QList<ListedAgent> listAgents(const QList<AgentSession>& known, const AgentScan& scan, const QHash<qint64, QString>& terminals, const QString& root) {
    QList<RunningAgent> left = scan.agents;
    QList<ListedAgent> rows;
    for (const AgentSession& session : known) {
        ListedAgent row{session, true, session.reportsItself() ? session.id : QString(), {}};
        const auto same = std::find_if(left.begin(), left.end(), [&](const RunningAgent& agent) {
            return session.reportsItself() ? agent.conversation == session.id : isInTerminalOf(agent, session, terminals);
        });
        if (same != left.end()) {
            join(row, *same);
            left.erase(same);
        } else if (scan.knowsEveryClaude && session.reportsItself() && session.agent == QLatin1StringView(kClaudeCode)) {
            continue;
        }
        rows.append(row);
    }
    for (const RunningAgent& agent : std::as_const(left)) {
        ListedAgent row = rowFor(agent);
        for (const qint64 process : agent.lineage) {
            if (terminals.contains(process)) {
                row.session.terminal = terminals.value(process);
                break;
            }
        }
        rows.append(row);
    }
    const auto rank = [](const ListedAgent& row) { return row.session.phase == Phase::Waiting ? 0 : row.session.phase == Phase::Done ? 1 : 2; };
    QHash<QString, bool> isOurs;
    for (const ListedAgent& row : std::as_const(rows)) {
        isOurs.insert(row.session.id, !root.isEmpty() && belongsToProject(row.session.folder, root));
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const ListedAgent& a, const ListedAgent& b) {
        return std::tuple(!isOurs.value(a.session.id), rank(a), b.session.since) < std::tuple(!isOurs.value(b.session.id), rank(b), a.session.since);
    });
    return rows;
}

}  // namespace je
