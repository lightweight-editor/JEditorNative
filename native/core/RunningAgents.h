#pragma once

#include "core/AgentSessions.h"
#include "core/AgentUsage.h"
#include "core/ProcessList.h"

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
    /// 只有 Claude Code 與 Codex 會留下狀態 / Only Claude Code and Codex leave their state behind.
    std::optional<AgentSession::Phase> phase;
    QString message;
    QDateTime since;
    /// 它自己與上層的程序，由近到遠。直接在終端機裡啟動時，終端機的程序就是它自己
    /// Its own process and those above it, the nearest first. Started directly in a terminal, it is the terminal's process itself.
    QList<qint64> lineage;
};

/// 從程式名稱與命令列認出代理；桌面程式與只在背景服務別的程式的不算
/// Recognizes an agent by its program and command line. Desktop programs, and those that only serve another program, do not count.
QString agentOfProcess(const QString& name, const QString& commandLine);

struct AgentScan {
    QList<RunningAgent> agents;
    /// Claude Code 自己登記了執行中的工作階段，所以沒有列出的就是結束了
    /// Claude Code registers its running sessions, so one that is not listed has ended.
    bool knowsEveryClaude = false;
};

/// 掃描執行中的代理：Claude Code 看它自己登記的工作階段，其他的看程序清單，Codex 再對上它的紀錄檔。會讀磁碟，只能在工作執行緒呼叫。
/// Scans for running agents: Claude Code through the sessions it registers, the others through the process list, and Codex is then matched
/// with its log. Reads the disk, so call it on a worker only.
class AgentScanner {
public:
    /// 列出所有程序要約 20 毫秒的 CPU，所以隔這麼久才列一次；中間只確認已知的還在不在
    /// Listing every process costs about 20 ms of CPU, so it is done this seldom. In between it only checks those it knows.
    static constexpr int kListMs = 15000;

    explicit AgentScanner(UsageFolders folders) : folders_(std::move(folders)) {}
    AgentScan scan();

private:
    struct CodexLog {
        QString conversation;
        QString folder;
        bool isChild = false;
        qint64 modified = -1;
        AgentSession::Phase phase = AgentSession::Phase::Done;
        QDateTime since;
    };

    struct Seen {
        QString name;
        qint64 parent = 0;
        QString agent;
    };

    void listProcesses();
    QList<RunningAgent> claudeSessions();
    QList<RunningAgent> otherAgents(const QList<ProcessInfo>& processes);
    void matchCodex(QList<RunningAgent>& agents);
    CodexLog& codexLog(const UsageSource& source);

    UsageFolders folders_;
    QElapsedTimer listed_;
    QDateTime listedAt_;
    /// 每個程序的上層 / The parent of each process.
    QHash<qint64, qint64> parents_;
    QList<RunningAgent> others_;
    /// 讀命令列比列出程序慢，而它不會變 / Reading a command line is slower than listing the processes, and it does not change.
    QHash<qint64, Seen> seen_;
    /// 每個紀錄檔的開頭只讀一次 / The beginning of each log is read only once.
    QHash<QString, CodexLog> codexLogs_;
};

/// 清單裡的一列 / One row of the list.
struct ListedAgent {
    AgentSession session;
    /// 只知道它在執行時是 false / False when all that is known is that it runs.
    bool knowsPhase = true;
    QString conversation;
    QString title;

    bool operator==(const ListedAgent&) const = default;
};

/// 把回報過狀態的與掃到的合在一起，同一個代理只有一列；root 這個專案的在前。terminals 是這個視窗的終端機：程序編號 → 名稱。
/// Joins the agents that reported their state with those found by scanning, one row for each. Those of the project at root come first.
/// terminals are this window's: the number of the process in it and its name.
QList<ListedAgent> listAgents(const QList<AgentSession>& known, const AgentScan& scan, const QHash<qint64, QString>& terminals, const QString& root);

}  // namespace je
