#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <optional>

namespace je {

/// 一個本機程序 / One local process.
struct ProcessInfo {
    qint64 pid = 0;
    QString name;
    QString commandLine;
    qint64 parent = 0;
};

/// 所有程序的編號、名稱與上層；不含命令列，所以很快 / Every process with its number, name and parent. Without command lines, so it is quick.
QList<ProcessInfo> allProcesses();
/// 讀不到時（例如別的使用者的程序）是空的 / Empty when it cannot be read, such as for another user's process.
QString processCommandLine(qint64 pid);

struct ProcessOrigin {
    QDateTime started;
    /// 目前的工作資料夾 / Its current working folder.
    QString folder;
};
/// 讀不到的部分是空的，已經結束的全部是空的 / What cannot be read stays empty, and so does everything about a process that has ended.
ProcessOrigin processOrigin(qint64 pid);

struct ProcessUse {
    /// 已經結束或查不到時是空的 / Empty when it has ended or cannot be asked.
    QDateTime started;
    /// 只屬於它自己的位元組，不含和別人共用的；查不到時是 0 / Bytes that belong to it alone, without what it shares; 0 when unknown.
    qint64 memory = 0;
};
/// 比 processOrigin 快，不讀資料夾 / Quicker than processOrigin, as it does not read the folder.
ProcessUse processUse(qint64 pid);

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
