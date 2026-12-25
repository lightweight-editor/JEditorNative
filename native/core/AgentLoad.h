#pragma once

#include "core/ProcessList.h"

#include <QList>
#include <QMultiHash>
#include <QStringList>

namespace je {

/// 每個程序直接啟動的程式 / The programs that each process started itself.
using ProcessChildren = QMultiHash<qint64, ProcessInfo>;
ProcessChildren childrenOf(const QList<ProcessInfo>& processes);

/// 一個程序和它啟動的所有程式一共用掉的位元組 / The bytes that a process uses together with everything it started.
qint64 memoryWith(qint64 pid, const ProcessChildren& children);

/// 關掉代理的終端機會跟著結束的程式，給人看的說明：代理後來啟動的（例如開發伺服器），以及同一個終端機裡別的。和代理一起啟動的輔助程式（例如 MCP 伺服器）不算。
/// terminal 是終端機的程序。會列出所有程序，只能在工作執行緒呼叫。
/// The programs that would end together with the agent's terminal, described for a person: what the agent started later, such as a development
/// server, and others in the same terminal. Helpers that began together with the agent, such as MCP servers, do not count. The terminal's own
/// process is terminal. Lists every process: workers only.
QStringList programsBesideAgent(qint64 agent, qint64 terminal);

}  // namespace je
