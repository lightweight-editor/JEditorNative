#pragma once

#include <QString>
#include <QStringList>

namespace je {

/// 把 stdin 與 stdout 接到 debugpy 連接埠的命令。編輯器透過程序的管線說 DAP，所以不必載入 Qt Network；
/// 附加到執行中的程式，以及偵錯子程序時使用。
/// A command that joins stdin and stdout to a debugpy port. The editor speaks DAP over a process's pipes and so never
/// loads Qt Network. Used to attach to a running program and to debug child processes.
QStringList debugBridgeCommand(const QString& python, const QString& host, int port);

}  // namespace je
