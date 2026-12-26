#pragma once

#include "core/ProcessList.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

struct RunningAgent;

/// WSL 裡執行中的代理。只問已經在執行的發行版，所以不會叫醒任何一個；WSL 沒有在執行時，連 wsl.exe 都不啟動。
/// The agents that run in WSL. Only distributions that run already are asked, so none is woken. While WSL does not run, not even wsl.exe is
/// started.
class WslAgents {
public:
    /// 有代理時多久問一次；它在執行，發行版本來就醒著。問一次要約 250 毫秒的 CPU，所以不更勤
    /// How often to ask while there are agents, which keep their distribution awake anyway. Asking costs about 250 ms of CPU, so it is not more often.
    static constexpr int kBusyMs = 30000;
    /// 沒有代理時隔久一點：閒置的發行版約 15 秒後休息，問得太勤它就一直醒著
    /// Less often without any: an idle distribution goes to rest after about 15 seconds, and asking too often would keep it awake.
    static constexpr int kIdleMs = 60000;
    /// 沒有回應時停這麼久 / How long to leave it alone when it did not answer.
    static constexpr int kPauseMs = 10 * 60 * 1000;

    /// 測試時換成別的程式 / Tests use another program.
    explicit WslAgents(QString program = defaultProgram()) : program_(std::move(program)) {}

    /// 會等 wsl.exe，只能在工作執行緒呼叫。processes 是剛列出的 / Waits for wsl.exe, so call it on a worker only. processes were just listed.
    QList<RunningAgent> find(const QList<ProcessInfo>& processes);

private:
    static QString defaultProgram();

    QString program_;
    QElapsedTimer asked_;
    qint64 waitMs_ = 0;
    QList<RunningAgent> agents_;
};

/// 從 wsl.exe -l --running -q 的輸出挑出值得問的：Docker 等工具自己用的不算
/// The distributions worth asking, from the output of wsl.exe -l --running -q. Those that tools such as Docker keep for themselves do not count.
QStringList runningDistributions(const QByteArray& output);
/// 在發行版裡交給 /bin/sh 的程式：列出像是代理的程序與 Claude Code 登記的工作階段。只讀，不寫任何檔案
/// What /bin/sh runs in the distribution. It lists the processes that may be agents and the sessions that Claude Code registers. It only reads.
QByteArray wslAgentScript();
QList<RunningAgent> readWslAgents(const QByteArray& output, const QString& distribution);
/// Linux 的路徑在 Windows 上怎麼開：/mnt/d/shop 是 D:/shop，其他的在 //wsl.localhost 底下
/// How Windows opens a Linux path: /mnt/d/shop is D:/shop, and everything else is below //wsl.localhost.
QString pathFromWsl(const QString& path, const QString& distribution);

}  // namespace je
