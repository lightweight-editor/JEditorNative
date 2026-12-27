#include "core/RunningAgents.h"

#include "core/AgentConversations.h"
#include "core/LaunchRequest.h"
#include "core/LspTypes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <limits>
#include <tuple>
#include <utility>

namespace je {

namespace {

using Phase = AgentSession::Phase;

constexpr qint64 kMaxSessionBytes = 64 * 1024;
constexpr int kMaxAncestors = 32;
// 登記的時間與系統記的啟動時間有落差 / The registered time and the system's start time differ a little.
constexpr qint64 kStartSlackMs = 10000;
// 剛寫完的紀錄還看不出這一輪結束了沒有，要再看一次 / Right after writing, a log does not tell yet whether the turn is over, so it is looked at again.
constexpr qint64 kSettledMs = 12000;

struct AgentProcess {
    const char* agent;
    const char* command;
    /// 由 node 或 Python 執行時，腳本的路徑裡會有這一段；空的表示只看名稱 / Part of the script's path when node or Python runs it. Empty when only the
    /// name tells.
    const char* package;
    /// 名稱是常見的字，所以叫這個名字的 .py 或 .js 不算 / The name is a common word, so a .py or .js of that name does not count.
    bool isCommonWord = false;
};
// Claude Code 不在這裡：它的子程序也叫 claude，要看它自己登記的工作階段
// Claude Code is missing on purpose: its helpers are called claude as well, so its own list of sessions is used.
constexpr std::array kAgents{
    AgentProcess{kCodex, "codex", "@openai/codex"},
    AgentProcess{kGemini, "gemini", "@google/gemini-cli"},
    AgentProcess{kAntigravity, "agy", ""},
    AgentProcess{kCopilot, "copilot", "@github/copilot"},
    AgentProcess{"Cursor CLI", "cursor-agent", "/cursor-agent/"},
    AgentProcess{kOpenCode, "opencode", "/opencode-ai/"},
    AgentProcess{kKilo, "kilo", "@kilocode/cli", true},
    AgentProcess{kQwen, "qwen", "@qwen-code/qwen-code"},
    AgentProcess{kKimi, "kimi", "@moonshot-ai/kimi-code"},
    AgentProcess{kPi, "pi", "/pi-coding-agent/", true},
    AgentProcess{kDroid, "droid", "@factory/cli", true},
    AgentProcess{kGoose, "goose", "", true},
    AgentProcess{kCrush, "crush", "@charmland/crush", true},
    AgentProcess{"Amp", "amp", "@ampcode/cli", true},
    AgentProcess{"Amp", "amp", "@sourcegraph/amp", true},
    AgentProcess{"Aider", "aider", "/aider/"},
    AgentProcess{"Cline CLI", "cline", "/node_modules/cline/"},
    AgentProcess{"Kiro CLI", "kiro-cli", ""},
    AgentProcess{"Kiro CLI", "kiro-cli-chat", ""},
    AgentProcess{"Auggie", "auggie", "@augmentcode/auggie"},
    AgentProcess{"Grok Build", "grok", "@xai-official/grok", true},
    AgentProcess{"Mistral Vibe", "vibe", "", true},
    AgentProcess{"Junie", "junie", "@jetbrains/junie"},
};
// Linux 上的 node 把主執行緒改名為 MainThread / On Linux node names its main thread MainThread.
constexpr std::array kInterpreters{"node", "bun", "deno", "python", "mainthread"};
// 這些子命令是給別的程式用的，沒有人在和它對話 / These subcommands serve another program, and nobody talks to them.
constexpr std::array kServing{"app-server", "exec-server", "mcp-server", "sandbox", "--acp", "--experimental-acp"};
// 這些字太常見，只有緊接在程式後面才算 / These words are too common to count anywhere but right after the program.
constexpr std::array kServingFirst{"server", "serve", "mcp", "acp", "mic-serve"};

/// 去掉資料夾與副檔名，大小寫照舊 / Without the folder and the ending, in its own case.
QString programName(const QString& path) {
    const QString name = path.section(u'/', -1);
    for (const char* ending : {".exe", ".js", ".mjs", ".cjs", ".py"}) {
        if (name.endsWith(QLatin1StringView(ending), Qt::CaseInsensitive)) {
            return name.chopped(static_cast<qsizetype>(qstrlen(ending)));
        }
    }
    return name;
}

bool isInterpreter(const QString& name) {
    return std::any_of(kInterpreters.cbegin(), kInterpreters.cend(), [&name](const char* each) { return name.startsWith(QLatin1StringView(each), Qt::CaseInsensitive); });
}

QList<qint64> lineageOf(qint64 pid, const QHash<qint64, qint64>& parents) {
    QList<qint64> lineage{pid};
    // 上層結束後編號可能被重用，形成迴圈 / The number of a parent that ended may be used again, which can form a loop.
    for (qint64 next = parents.value(pid); next > 0 && lineage.size() < kMaxAncestors && !lineage.contains(next); next = parents.value(next)) {
        lineage.append(next);
        // 從另一個代理開啟編輯器，也要看得到使用者在這裡另開的代理。
        // An agent that started the editor must not hide the agents the user starts here.
        if (next == QCoreApplication::applicationPid()) {
            break;
        }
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

bool isInTerminalOf(const RunningAgent& agent, const AgentSession& session, const QHash<qint64, QString>& terminals) {
    if (!agent.distribution.isEmpty()) {
        return !agent.terminal.isEmpty() && agent.terminal == session.terminal;
    }
    for (const qint64 process : agent.lineage) {
        if (const auto terminal = terminals.constFind(process); terminal != terminals.cend()) {
            return *terminal == session.terminal;
        }
    }
    // 別的編輯器視窗的終端機：名稱以那個編輯器的程序編號開頭 / Another editor's terminal, whose name begins with that editor's process.
    return agent.lineage.contains(session.terminal.section(u'-', 0, 0).toLongLong()) && pathKey(agent.folder) == pathKey(session.folder);
}

bool tellsWaiting(const QString& agent) {
    return agent == QLatin1StringView(kClaudeCode) || agent == QLatin1StringView(kAntigravity);
}

void join(ListedAgent& row, const RunningAgent& agent) {
    AgentSession& session = row.session;
    // 代理自己的 hook 最準；它漏掉結尾時，以後來的紀錄為準
    // An agent's own hooks are the most exact. When they missed the end, what was written later counts.
    const bool isNewer = agent.phase && *agent.phase != Phase::Working && agent.since > session.since;
    // 大部分的紀錄看不出它在等核准，只看得出還沒結束；終端機看得出來 / Most logs do not tell that an agent waits for approval, only that it is not done.
    // Its terminal does.
    const bool isVague = agent.phase == Phase::Working && session.phase == Phase::Waiting && !tellsWaiting(agent.agent);
    if (agent.phase && !isVague && (!session.reportsItself() || isNewer) && *agent.phase != session.phase) {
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
    row.answer = agent.answer;
    row.pid = agent.distribution.isEmpty() ? agent.pid : 0;
    row.memory = agent.memory;
    row.distribution = agent.distribution;
}

ListedAgent rowFor(const RunningAgent& agent) {
    // WSL 裡的編號和 Windows 的會重複，也不能拿來操作 Windows 的程序 / A number from WSL may also exist on Windows, and must never be used on a process there.
    if (!agent.distribution.isEmpty()) {
        return {{QStringLiteral("wsl:%1:%2").arg(agent.distribution).arg(agent.pid), agent.agent, agent.folder, agent.terminal, agent.phase.value_or(Phase::Working), agent.message, agent.since},
                agent.phase.has_value(), {}, agent.title, {}, 0, 0, agent.distribution};
    }
    const QString id = agent.conversation.isEmpty() ? QStringLiteral("process:%1").arg(agent.pid) : agent.conversation;
    return {{id, agent.agent, agent.folder, {}, agent.phase.value_or(Phase::Working), agent.message, agent.since}, agent.phase.has_value(), agent.conversation, agent.title, agent.answer,
            agent.pid, agent.memory};
}

bool runsAgent(const AgentProcess& agent, const QString& program, const QString& script) {
    const QLatin1StringView command(agent.command);
    if (script.isEmpty()) {
        // 桌面版的名稱大寫開頭，命令列版的都是小寫 / Desktop programs begin with a capital, while the commands are all lower case.
        return program == command;
    }
    const QLatin1StringView package(agent.package);
    const QString file = script.section(u'/', -1);
    return (agent.isCommonWord ? file : programName(file)) == command || (!package.isEmpty() && script.contains(package));
}

/// 只在背景服務別的程式，沒有人在和它對話 / Only serves another program, and nobody talks to it.
bool isServing(const QStringList& arguments, qsizetype program) {
    const auto first = std::find_if(arguments.cbegin() + std::min(program + 1, arguments.size()), arguments.cend(), [](const QString& each) { return !each.startsWith(u'-'); });
    return std::any_of(kServing.cbegin(), kServing.cend(), [&arguments](const char* each) { return arguments.contains(QLatin1StringView(each)); })
           || (first != arguments.cend() && std::any_of(kServingFirst.cbegin(), kServingFirst.cend(), [&first](const char* each) { return *first == QLatin1StringView(each); }));
}

}  // namespace

bool recordsItsUse(const QString& agent) {
    return logFormat(agent) != LogFormat::None;
}

QString agentOfProcess(const QString& name, const QString& commandLine) {
    return agentOfProcess(name, QProcess::splitCommand(commandLine));
}

QStringList agentProgramNames() {
    QStringList names;
    for (const AgentProcess& agent : kAgents) {
        names.append(QString::fromLatin1(agent.command));
    }
    for (const char* interpreter : kInterpreters) {
        names.append(QString::fromLatin1(interpreter));
    }
    names.removeDuplicates();
    return names;
}

QString agentOfProcess(const QString& name, QStringList arguments) {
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
    if (runsScript && script == arguments.cend()) {
        return {};
    }
    const QString scriptPath = runsScript ? *script : QString();
    const auto found = std::find_if(kAgents.cbegin(), kAgents.cend(), [&](const AgentProcess& agent) { return runsAgent(agent, program, scriptPath); });
    const bool serves = isServing(arguments, runsScript ? std::distance(arguments.cbegin(), script) : 0);
    return found == kAgents.cend() || serves ? QString() : QString::fromLatin1(found->agent);
}

void AgentScanner::listProcesses() {
    listedAt_ = QDateTime::currentDateTimeUtc();
    const QList<ProcessInfo> processes = allProcesses();
    parents_.clear();
    for (const ProcessInfo& process : processes) {
        parents_.insert(process.pid, process.parent);
    }
    children_ = childrenOf(processes);
    // 編輯器和它的終端機不能再計入外層代理的記憶體。
    // Keep the editor and its terminals out of the enclosing agent's memory total.
    const qint64 editor = QCoreApplication::applicationPid();
    children_.removeIf([editor](ProcessChildren::iterator it) { return it.value().pid == editor; });
    others_ = otherAgents(processes);
    inWsl_ = wsl_.find(processes);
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
    matchLogs(others);
    scan.agents.append(others);
    for (RunningAgent& agent : scan.agents) {
        agent.memory = memoryWith(agent.pid, children_);
    }
    scan.agents.append(inWsl_);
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
    keepUpperAgents(agents);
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

void keepUpperAgents(QList<RunningAgent>& agents) {
    // npm 裝的代理由 node 啟動真正的程式，兩個都認得出來，只算上面那個 / An agent from npm is node starting the real program. Both are
    // recognized, and only the upper one counts.
    const QList<RunningAgent> all = agents;
    agents.removeIf([&all](const RunningAgent& agent) {
        return std::any_of(all.cbegin(), all.cend(), [&agent](const RunningAgent& each) { return each.pid != agent.pid && agent.lineage.contains(each.pid); });
    });
}

std::optional<RunningAgent> registeredClaude(const QJsonObject& session, qint64 pid, const QDateTime& started) {
    const qint64 registered = session.value("startedAt").toInteger();
    // 直接關掉的會留下檔案，編號之後可能給了別的程式 / A killed one leaves its file, and its number may belong to another program by now.
    if (pid <= 0 || session.value("pid").toInteger() != pid || session.value("sessionId").toString().isEmpty() || !started.isValid()
        || started.toMSecsSinceEpoch() > registered + kStartSlackMs) {
        return std::nullopt;
    }
    return RunningAgent{.pid = pid,
                        .agent = QLatin1StringView(kClaudeCode),
                        .folder = QDir::cleanPath(session.value("cwd").toString()),
                        .conversation = session.value("sessionId").toString(),
                        .title = session.value("name").toString().simplified(),
                        .phase = claudePhase(session.value("status").toString()),
                        .message = session.value("waitingFor").toString().simplified(),
                        .since = QDateTime::fromMSecsSinceEpoch(session.value("statusUpdatedAt").toInteger(registered), QTimeZone::UTC)};
}

QList<RunningAgent> AgentScanner::claudeSessions() {
    QList<RunningAgent> agents;
    const QDir folder(sessionFolder(folders_));
    const QStringList files = folders_.claude.isEmpty() ? QStringList() : folder.entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const QString& name : files) {
        const QJsonObject json = readJson(folder.filePath(name));
        const qint64 pid = json.value("pid").toInteger();
        const QDateTime started = pid > 0 ? processOrigin(pid).started : QDateTime();
        std::optional<RunningAgent> agent = registeredClaude(json, pid, started);
        if (!agent) {
            continue;
        }
        // 編號很快就會重用，所以也看它是不是列出之後才啟動的 / Numbers are used again quickly, so whether it started after the listing counts as well.
        if (!parents_.contains(pid) || started > listedAt_) {
            listProcesses();
        }
        agent->lineage = lineageOf(pid, parents_);
        agents.append(*agent);
        if (agents.constLast().phase.value_or(Phase::Working) != Phase::Working) {
            readAnswer(agents.last(), claudeLog(agents.constLast()));
        }
    }
    return agents;
}

AgentScanner::Log& AgentScanner::logOf(const UsageSource& source) {
    Log& log = logs_[source.path];
    // 一行一行寫的，開頭寫好就不會變 / Once written, the beginning of a log that grows line by line stays the same.
    const bool mayChange = source.isReadWhole() || log.heads.isEmpty() || log.heads.first().folder.isEmpty();
    if (log.modified < 0 || (log.modified != source.modified && mayChange)) {
        log.heads = readHeads(source);
    } else if (log.modified != source.modified && log.heads.size() == 1) {
        log.heads.first().modified = source.modified;
    }
    log.modified = source.modified;
    return log;
}

UsageSource AgentScanner::claudeLog(const RunningAgent& agent) {
    static const QRegularExpression special(QStringLiteral("[^A-Za-z0-9]"));
    const QDir projects(folders_.claude);
    const QString name = agent.conversation + QStringLiteral(".jsonl");
    QString& path = claudeLogs_[agent.conversation];
    if (path.isEmpty()) {
        // 資料夾的名稱由專案的路徑來；太長的會改寫，才需要一個一個看
        // The folder is named after the project's path. Long ones are written differently, and only then every folder is looked at.
        const QString likely = projects.filePath(QString(agent.folder).replace(special, QStringLiteral("-")) + u'/' + name);
        const bool isThere = QFileInfo::exists(likely);
        const QStringList folders = isThere ? QStringList() : projects.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        const auto found = std::find_if(folders.cbegin(), folders.cend(), [&](const QString& folder) { return projects.exists(folder + u'/' + name); });
        // 還沒有寫的，下次再找 / One that has not been written yet is looked for again.
        path = isThere ? likely : found == folders.cend() ? QString() : projects.filePath(*found + u'/' + name);
    }
    return {.agent = agent.agent, .key = {}, .path = path, .modified = QFileInfo(path).lastModified().toMSecsSinceEpoch(), .conversation = agent.conversation, .folder = {}};
}

void AgentScanner::readAnswer(RunningAgent& agent, const UsageSource& source) {
    if (!agent.phase || *agent.phase == Phase::Working || source.path.isEmpty()) {
        return;
    }
    Answer& answer = answers_[agent.conversation];
    if (answer.modified != source.modified) {
        answer = {source.modified, lastAnswer(source)};
    }
    agent.answer = answer.text;
}

LogPhase AgentScanner::phaseIn(Log& log, const UsageSource& source, const QString& conversation) {
    Log::State& state = log.states[conversation];
    if (state.readAt < source.modified + kSettledMs) {
        state.readAt = QDateTime::currentMSecsSinceEpoch();
        state.phase = phaseOf(source, conversation);
    }
    return state.phase;
}

QList<AgentScanner::Candidate> AgentScanner::recentConversations(const QString& name, qint64 earliest) {
    QList<Candidate> candidates;
    const QList<UsageSource> sources = findUsageSources(folders_, name);
    for (const UsageSource& source : sources) {
        if (source.modified >= earliest) {
            for (const LogHead& head : std::as_const(logOf(source).heads)) {
                candidates.append({head, source});
            }
        }
    }
    candidates.removeIf([](const Candidate& each) { return each.head.isChild || each.head.conversation.isEmpty(); });
    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.head.modified > b.head.modified; });
    return candidates;
}

void AgentScanner::useConversation(RunningAgent& agent, const Candidate& match) {
    Log& log = logs_[match.source.path];
    const LogPhase phase = phaseIn(log, match.source, match.head.conversation);
    if (agent.folder.isEmpty()) {
        agent.folder = match.head.folder;
    } else {
        auto& owner = log.states[match.head.conversation];
        owner.process = agent.pid;
        owner.started = agent.since.toMSecsSinceEpoch();
        owner.matched = match.head.modified;
    }
    agent.conversation = match.head.conversation;
    agent.title = match.head.title;
    agent.phase = phase.phase;
    readAnswer(agent, match.source);
    agent.since = phase.since.isValid() ? phase.since : phase.phase ? QDateTime::fromMSecsSinceEpoch(match.head.modified, QTimeZone::UTC) : agent.since;
}

void AgentScanner::matchLogsOf(const QString& name, QList<RunningAgent>& agents) {
    qint64 earliest = std::numeric_limits<qint64>::max();
    QHash<qint64, qint64> live;
    QList<RunningAgent*> ours;
    for (RunningAgent& agent : agents) {
        if (agent.agent == name && agent.since.isValid()) {
            ours.append(&agent);
            live.insert(agent.pid, agent.since.toMSecsSinceEpoch());
            earliest = std::min(earliest, agent.since.toMSecsSinceEpoch());
        }
    }
    const auto candidates = recentConversations(name, earliest);
    // 以系統管理員執行的看不到資料夾，只有一個時拿別人挑剩的；不只一個就分不出來，不猜
    // The folder of one that runs as administrator cannot be seen. A single one gets what the others leave; several cannot be told apart, so
    // there is no guessing.
    const auto isHidden = [](const RunningAgent* agent) { return agent->folder.isEmpty(); };
    if (std::count_if(ours.cbegin(), ours.cend(), isHidden) > 1) {
        ours.removeIf(isHidden);
    }
    std::stable_sort(ours.begin(), ours.end(), [&isHidden](const RunningAgent* a, const RunningAgent* b) {
        return isHidden(a) != isHidden(b) ? !isHidden(a) : a->since > b->since;
    });
    QSet<QString> taken;
    for (RunningAgent* const each : std::as_const(ours)) {
        RunningAgent& agent = *each;
        const auto folder = pathKey(agent.folder);
        const auto eligible = [&](const Candidate& candidate) {
            const auto& head = candidate.head;
            if (head.modified < live.value(agent.pid) || taken.contains(head.conversation) || (!folder.isEmpty() && pathKey(head.folder) != folder)) {
                return false;
            }
            // 同目錄的兩人輪流回覆時不交換對話。前任已結束，也要有新寫入才算接手。
            // Alternating replies in one folder must not swap conversations. After an exit, only a new write can hand one over.
            const auto owner = logs_[candidate.source.path].states.value(head.conversation);
            return !owner.process || (agent.pid == owner.process && live.value(agent.pid) == owner.started)
                   || (live.value(owner.process) != owner.started && head.modified > owner.matched);
        };
        const auto found = std::find_if(candidates.cbegin(), candidates.cend(), eligible);
        if (found == candidates.cend() || (folder.isEmpty() && std::any_of(found + 1, candidates.cend(), eligible))) {
            continue;
        }
        taken.insert(found->head.conversation);
        useConversation(agent, *found);
    }
}

void AgentScanner::matchLogs(QList<RunningAgent>& agents) {
    QSet<QString> names;
    for (const RunningAgent& agent : std::as_const(agents)) {
        if (recordsItsUse(agent.agent)) {
            names.insert(agent.agent);
        }
    }
    for (const QString& name : std::as_const(names)) {
        matchLogsOf(name, agents);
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
        for (const qint64 process : agent.distribution.isEmpty() ? agent.lineage : QList<qint64>()) {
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
