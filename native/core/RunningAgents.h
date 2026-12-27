#pragma once

#include "core/AgentLoad.h"
#include "core/AgentSessions.h"
#include "core/AgentUsage.h"
#include "core/ProcessList.h"
#include "core/WslAgents.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QString>

#include <optional>

namespace je {

/// 這台電腦上執行中的一個命令列代理，不必先設定任何東西就找得到
/// A command-line agent that runs on this computer, found without setting anything up.
struct RunningAgent {
    qint64 pid = 0;
    QString agent;
    /// 讀不到時是空的 / Empty when it cannot be read.
    QString folder;
    /// 對話的代號，和用量的 UsageRow::conversation 相同 / The conversation's id, the same as UsageRow::conversation.
    QString conversation;
    QString title;
    /// 有的代理不會留下狀態 / Some agents leave no trace of their state.
    std::optional<AgentSession::Phase> phase;
    QString message;
    QDateTime since;
    /// 它自己與上層的程序，由近到遠。直接在終端機裡啟動時，終端機的程序就是它自己
    /// Its own process and those above it, the nearest first. Started directly in a terminal, it is the terminal's process itself.
    QList<qint64> lineage;
    /// 停下來之前最後說的話的開頭 / The start of the last thing it said before it stopped.
    QString answer = {};
    /// 它和它啟動的程式一共用掉的位元組；不知道是 0 / The bytes that it and the programs it started use together; 0 when unknown.
    qint64 memory = 0;
    /// 在哪個 WSL 發行版裡；在 Windows 上執行的是空的。有的話，pid 與 lineage 是那裡面的編號
    /// The WSL distribution that it runs in, or empty on Windows itself. When set, pid and lineage are numbers of that distribution.
    QString distribution = {};
    /// WSL 裡的看不出上層的 Windows 程序，所以靠環境變數認出它的終端機 / From inside WSL the Windows processes above cannot be seen, so an environment
    /// variable tells its terminal.
    QString terminal = {};
};

/// 這個代理有沒有把用量記在這台電腦上 / Whether this agent records on this computer what it used.
bool recordsItsUse(const QString& agent);

/// 從程式名稱與命令列認出代理；桌面程式與只在背景服務別的程式的不算
/// Recognizes an agent by its program and command line. Desktop programs, and those that only serve another program, do not count.
QString agentOfProcess(const QString& name, const QString& commandLine);
QString agentOfProcess(const QString& name, QStringList arguments);
/// 可能是代理的程式名稱，連同執行它們的直譯器 / The names of programs that may be agents, and of the interpreters that run them.
QStringList agentProgramNames();
/// Claude Code 登記的工作階段；程序在登記之後才啟動，就是別的程式用了同一個編號
/// The session that Claude Code registered. A process that started after that is another program with the same number.
std::optional<RunningAgent> registeredClaude(const QJsonObject& session, qint64 pid, const QDateTime& started);
/// 代理啟動的代理不算，只留上面那個 / An agent that an agent started does not count, only the upper one stays.
void keepUpperAgents(QList<RunningAgent>& agents);

struct AgentScan {
    QList<RunningAgent> agents;
    /// Claude Code 自己登記了執行中的工作階段，所以沒有列出的就是結束了
    /// Claude Code registers its running sessions, so one that is not listed has ended.
    bool knowsEveryClaude = false;
};

/// 掃描執行中的代理：Claude Code 看它自己登記的工作階段，其他的看程序清單，再對上它們的紀錄。會讀磁碟，只能在工作執行緒呼叫。
/// Scans for running agents: Claude Code through the sessions it registers, the others through the process list, which are then matched with
/// their logs. Reads the disk, so call it on a worker only.
class AgentScanner {
public:
    /// 列出所有程序要約 20 毫秒的 CPU，所以隔這麼久才列一次；中間只確認已知的還在不在
    /// Listing every process costs about 20 ms of CPU, so it is done this seldom. In between it only checks those it knows.
    static constexpr int kListMs = 15000;

    explicit AgentScanner(UsageFolders folders) : folders_(std::move(folders)) {}
    AgentScan scan();

private:
    /// 一個紀錄檔裡的對話；檔案變了才重看 / The conversations in one log, looked at again only when the file changed.
    struct Log {
        qint64 modified = -1;
        QList<LogHead> heads;
        /// 狀態是檔案寫到什麼時候時看的 / What the state was, and as of which moment of the file.
        struct State {
            qint64 readAt = 0;
            LogPhase phase;
            qint64 process = 0;
            qint64 started = 0;
            qint64 matched = 0;
        };
        QHash<QString, State> states;
    };

    struct Seen {
        QString name;
        qint64 parent = 0;
        QString agent;
    };

    void listProcesses();
    QList<RunningAgent> claudeSessions();
    QList<RunningAgent> otherAgents(const QList<ProcessInfo>& processes);
    struct Candidate {
        LogHead head;
        UsageSource source;
    };
    QList<Candidate> recentConversations(const QString& name, qint64 earliest);
    void useConversation(RunningAgent& agent, const Candidate& match);
    void matchLogs(QList<RunningAgent>& agents);
    void matchLogsOf(const QString& name, QList<RunningAgent>& agents);
    Log& logOf(const UsageSource& source);
    static LogPhase phaseIn(Log& log, const UsageSource& source, const QString& conversation);
    /// 停下來時最後說了什麼；工作中的還會變，不讀 / What it said last once it stopped. While it works that still changes, so it is not read.
    void readAnswer(RunningAgent& agent, const UsageSource& source);
    UsageSource claudeLog(const RunningAgent& agent);

    UsageFolders folders_;
    WslAgents wsl_;
    QList<RunningAgent> inWsl_;
    QElapsedTimer listed_;
    QDateTime listedAt_;
    /// 每個程序的上層 / The parent of each process.
    QHash<qint64, qint64> parents_;
    ProcessChildren children_;
    QList<RunningAgent> others_;
    /// 讀命令列比列出程序慢，而它不會變 / Reading a command line is slower than listing the processes, and it does not change.
    QHash<qint64, Seen> seen_;
    QHash<QString, Log> logs_;
    struct Answer {
        qint64 modified = -1;
        QString text;
    };
    QHash<QString, Answer> answers_;
    /// Claude Code 的對話寫在哪個檔案 / Which file a conversation of Claude Code is written to.
    QHash<QString, QString> claudeLogs_;
};

/// 清單裡的一列 / One row of the list.
struct ListedAgent {
    AgentSession session;
    /// 只知道它在執行時是 false / False when all that is known is that it runs.
    bool knowsPhase = true;
    QString conversation;
    QString title;
    QString answer = {};
    qint64 pid = 0;
    qint64 memory = 0;
    /// 在哪個 WSL 發行版裡 / The WSL distribution that it runs in.
    QString distribution = {};

    bool operator==(const ListedAgent&) const = default;
};

/// 把回報過狀態的與掃到的合在一起，同一個代理只有一列；root 這個專案的在前。terminals 是這個視窗的終端機：程序編號 → 名稱。
/// Joins the agents that reported their state with those found by scanning, one row for each. Those of the project at root come first.
/// terminals are this window's: the number of the process in it and its name.
QList<ListedAgent> listAgents(const QList<AgentSession>& known, const AgentScan& scan, const QHash<qint64, QString>& terminals, const QString& root);

}  // namespace je
