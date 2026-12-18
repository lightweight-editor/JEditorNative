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

/// 在 PATH 的絕對目錄中找 ssh 或 docker 這類用戶端，略過相對項目與專案內的檔案，避免專案裡的同名程式攔截。
/// Find a client such as ssh or docker in absolute PATH directories, skipping relative entries and anything
/// inside the project so a same-named program there cannot intercept the call.
QString trustedClient(const QString& name, const QProcessEnvironment& environment, const QString& project);

}  // namespace je
