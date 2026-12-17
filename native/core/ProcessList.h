#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace je {

/// 一個本機程序 / One local process.
struct ProcessInfo {
    qint64 pid = 0;
    QString name;
    QString commandLine;
};

/// 列出名稱符合 namePrefix（不分大小寫）的程序與它們的命令列；在背景執行緒呼叫，可能要幾十毫秒。
/// List the processes whose name starts with namePrefix (case-insensitive), with their command
/// lines; call it on a worker thread, it can take tens of milliseconds.
QList<ProcessInfo> listProcesses(const QString& namePrefix);

/// debugpy 監聽的位址 / The address debugpy listens on.
struct ListenAddress {
    QString host;
    int port = 0;
    friend bool operator==(const ListenAddress&, const ListenAddress&) = default;
};

/// 從命令列找出 `debugpy --listen [host:]port`；沒有時回傳空值。
/// Find `debugpy --listen [host:]port` in a command line; nothing when it is not there.
std::optional<ListenAddress> debugpyListenAddress(const QString& commandLine);

}  // namespace je
