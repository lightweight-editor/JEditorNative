#pragma once

#include "core/DockerContainers.h"
#include "core/RemoteHost.h"
#include "core/RunConfig.h"

#include <QFuture>
#include <QJsonObject>
#include <QMap>

namespace je {

/// 在遠端執行的一個設定，路徑都已換成遠端的 / One configuration to run on the host, with every path already remote.
struct RemoteProgram {
    /// 空白表示主機的 Python / Empty means the host's Python.
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QMap<QString, QString> environment;
    /// 遠端暫存資料夾的識別碼（32 個十六進位字元）；空白表示不需要 / The remote temporary folder's token, 32 hex
    /// digits; empty when none is needed.
    QString token;
    /// 要帶到暫存資料夾的本機檔案 / Local files taken along to the temporary folder.
    QStringList files;
    /// 報告取回到這個本機資料夾 / The local folder that receives the reports.
    QString directory;
    int forwardedPort = 0;
};

struct RemoteRequest {
    /// Tree 列出整個專案的檔案；Fetch 一次讀回 paths 裡的多個檔案（給遠端開發的鏡像用）。Probe 測試連線並回報開發板
    /// 型號與 Python；Install 在遠端用 pip 安裝 debugpy；Debug 和 Run 一樣只準備指令，讓除錯工作階段經由它說 DAP。
    /// Tree lists every file of the project; Fetch reads back the files in paths at once (for the remote
    /// development mirror). Probe tests the connection and reports the board model and Python; Install runs pip on the
    /// host to install debugpy; Debug, like Run, only prepares the command, through which the debug session speaks DAP.
    /// Exec 與 DebugExec 準備執行設定的指令（見 program）；Collect 取回那次執行留下的報告並刪掉遠端的暫存資料夾。
    /// Exec and DebugExec prepare a run configuration's command (see program); Collect brings back the reports of that
    /// run and removes its temporary folder on the host.
    enum class Action { List, Upload, Download, Run, Tree, Fetch, Lsp, Probe, Install, Debug, Exec, DebugExec, Collect };
    static constexpr int kMaxBytes = 4 * 1024 * 1024;
    static constexpr int kMaxEntries = 512;
    static constexpr int kMaxTreeFiles = 5000;
    static constexpr int kMaxFetchFiles = 200;
    static constexpr int kMaxFetchBytes = 16 * 1024 * 1024;
    static constexpr int kMaxReportBytes = 32 * 1024 * 1024;

    RemoteHost host;
    Action action = Action::List;
    QString path;
    QStringList arguments;
    QStringList paths;
    RemoteProgram program;
    /// Install 要安裝的套件：debugpy、pytest、coverage 或 basedpyright / The package Install installs: debugpy, pytest,
    /// coverage or basedpyright.
    QString package = QStringLiteral("debugpy");
    /// 只收檔案的主機要的密碼，只留在記憶體 / The password of a host that only takes files, kept in memory alone.
    QString password{};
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
    /// Probe：device tree 裡的型號（例如 Raspberry Pi 4 Model B Rev 1.4，沒有時為空）、處理器架構、debugpy 是否
    /// 可用，以及遠端專案資料夾是否存在。
    /// Probe: the device-tree model (Raspberry Pi 4 Model B Rev 1.4, say; empty without one), the processor
    /// architecture, whether debugpy is available and whether the remote project folder exists.
    QString boardModel;
    QString machine;
    bool debugpy = false;
    bool pytest = false;
    /// 找得到 Python 語言伺服器 / A Python language server was found.
    bool languageServer = false;
    bool rootExists = false;
    /// Upload：這台主機的其他檔案也會失敗，例如登入被拒 / Upload: the host's other files would fail too, for example after a
    /// refused login.
    bool hostFailed = false;
};

/// 瀏覽與傳輸在工作執行緒完成。執行腳本只準備指令，讓 Run 管理輸入、輸出與取消。
/// Workers browse and transfer files. For scripts, prepare the command for Run to own I/O and cancellation.
QFuture<RemoteResult> startRemoteRequest(RemoteRequest request);

/// 在 SSH 主機上執行語言伺服器的指令：遠端的轉接程式依序找 basedpyright、pyright、pylsp 或 jedi-language-server，
/// 並在本機鏡像與遠端資料夾之間轉換路徑。
/// The command that runs a language server on the SSH host. The remote relay finds basedpyright, pyright, pylsp or
/// jedi-language-server, in that order, and maps paths between the local mirror and the remote folder.
/// environment 帶著要傳進容器的變數值，啟動時要一起用 / environment carries the variable values handed to a container and has
/// to be used when starting it.
QStringList remoteLanguageServerCommand(const RemoteHost& host, QString* error, QProcessEnvironment* environment = nullptr);

/// 連線測試結果的說明文字（給設定對話框顯示）/ A readable summary of a connection test, for the settings dialog.
QString probeSummary(const RemoteResult& result);

/// 遠端除錯的 attach 參數：直接連到遠端 debugpy 的轉接器，並把本機專案對應到遠端資料夾。
/// The attach arguments of a remote debug session: talk to the remote debugpy adapter directly and map the local
/// project to the remote folder.
QJsonObject remoteDebugAttachArguments(const RemoteHost& host);

/// 在 PATH 的絕對目錄中找 ssh 或 docker 這類用戶端，略過相對項目與專案內的檔案，避免專案裡的同名程式攔截。
/// Find a client such as ssh or docker in absolute PATH directories, skipping relative entries and anything
/// inside the project so a same-named program there cannot intercept the call.
QString trustedClient(const QString& name, const QProcessEnvironment& environment, const QString& project);

/// ssh 與 sftp 共用的選項：不讀設定檔、不詢問、只接受已知的主機金鑰。
/// The options shared by ssh and sftp: no configuration files, no questions, known host keys only.
QStringList strictSshOptions();

/// 系統的 curl：Windows 優先用自帶的，不用 PATH 上可能被換掉的那一個；其他系統同 trustedClient。會讀磁碟，在工作執行緒呼叫。
/// The system's curl: on Windows its own copy rather than one found on PATH, elsewhere as trustedClient finds it. It
/// reads the disk, so call it on a worker.
QString findSystemCurl(const QString& project);

/// 容器主機的用戶端：依 Docker 分頁的引擎設定（自動、docker 或 podman）在 PATH 找，自動時先找 docker。
/// The client of a container host: found on PATH as the Docker tab's engine setting says (automatic, docker or
/// podman); automatic tries docker first.
QString containerClient(ContainerEngine choice, const QProcessEnvironment& environment, const QString& project);

/// 在容器裡執行的開頭參數；options 是 exec 自己的選項（使用者、變數等）。
/// The leading arguments that run inside a container; options are exec's own (user, variables and so on).
QStringList containerExecArguments(ContainerEngine engine, const QString& container, const QStringList& options = {});
/// 主機指定的使用者與變數；值放進 environment / The user and variables the host asks for; values go into environment.
QStringList containerHostOptions(const RemoteHost& host, QProcessEnvironment& environment);

}  // namespace je
