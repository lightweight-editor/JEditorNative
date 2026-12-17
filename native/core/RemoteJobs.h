#pragma once

#include "core/RemoteHost.h"
#include "core/RunConfig.h"

#include <QFuture>

namespace je {

struct RemoteRequest {
    enum class Action { List, Upload, Download, Run };
    static constexpr int kMaxBytes = 4 * 1024 * 1024;
    static constexpr int kMaxEntries = 512;

    RemoteHost host;
    Action action = Action::List;
    QString path;
    QStringList arguments;
};

struct RemoteEntry {
    QString name;
    bool directory = false;
    qint64 size = 0;
    qint64 modified = 0;
};

struct RemoteResult {
    QString error;
    QString pythonVersion;
    QList<RemoteEntry> entries;
    bool truncated = false;
    qint64 transferred = 0;
    RunCommand command;
};

/// 瀏覽與傳輸在工作執行緒完成。執行腳本只準備指令，讓 Run 管理輸入、輸出與取消。
/// Workers browse and transfer files. For scripts, prepare the command for Run to own I/O and cancellation.
QFuture<RemoteResult> startRemoteRequest(RemoteRequest request);

}  // namespace je
