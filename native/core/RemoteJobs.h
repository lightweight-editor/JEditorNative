#pragma once

#include "core/RemoteHost.h"
#include "core/RunConfig.h"

#include <QFuture>

namespace je {

struct RemoteRequest {
    /// Tree 列出整個專案的檔案；Fetch 一次讀回 paths 裡的多個檔案（給遠端開發的鏡像用）。
    /// Tree lists every file of the project; Fetch reads back the files in paths at once (for the remote
    /// development mirror).
    enum class Action { List, Upload, Download, Run, Tree, Fetch, Lsp };
    static constexpr int kMaxBytes = 4 * 1024 * 1024;
    static constexpr int kMaxEntries = 512;
    static constexpr int kMaxTreeFiles = 5000;
    static constexpr int kMaxFetchFiles = 200;
    static constexpr int kMaxFetchBytes = 16 * 1024 * 1024;

    RemoteHost host;
    Action action = Action::List;
    QString path;
    QStringList arguments;
    QStringList paths;
};

struct RemoteEntry {
    QString name;
    bool directory = false;
    qint64 size = 0;
    qint64 modified = 0;
};

struct FetchedFile {
    QString path;
    QByteArray data;
    QString error;
};

struct RemoteResult {
    QString error;
    QString pythonVersion;
    QList<RemoteEntry> entries;
    /// Tree：name 是相對於專案的路徑，modified 以毫秒計 / Tree: name is the project-relative path, modified in ms.
    QList<RemoteEntry> files;
    QList<FetchedFile> fetched;
    bool truncated = false;
    qint64 transferred = 0;
    RunCommand command;
};

/// 瀏覽與傳輸在工作執行緒完成。執行腳本只準備指令，讓 Run 管理輸入、輸出與取消。
/// Workers browse and transfer files. For scripts, prepare the command for Run to own I/O and cancellation.
QFuture<RemoteResult> startRemoteRequest(RemoteRequest request);

/// 在 SSH 主機上執行語言伺服器的指令：遠端的轉接程式依序找 basedpyright、pyright、pylsp 或 jedi-language-server，
/// 並在本機鏡像與遠端資料夾之間轉換路徑。
/// The command that runs a language server on the SSH host. The remote relay finds basedpyright, pyright, pylsp or
/// jedi-language-server, in that order, and maps paths between the local mirror and the remote folder.
QStringList remoteLanguageServerCommand(const RemoteHost& host, QString* error);

/// 在 PATH 的絕對目錄中找 ssh 或 docker 這類用戶端，略過相對項目與專案內的檔案，避免專案裡的同名程式攔截。
/// Find a client such as ssh or docker in absolute PATH directories, skipping relative entries and anything
/// inside the project so a same-named program there cannot intercept the call.
QString trustedClient(const QString& name, const QProcessEnvironment& environment, const QString& project);

}  // namespace je
