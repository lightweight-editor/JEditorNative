#pragma once

#include "core/ExtraLanguageServers.h"
#include "core/LspTypes.h"
#include "core/Notifications.h"
#include "core/ProjectLayout.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

namespace je {

class LspClient;
struct ProjectChanges;
struct LspPlan;

/// 專案層級的語言伺服器管理：每種語言一個主要伺服器加上任意多個附加伺服器，用到時才啟動，並保存各檔案的診斷。
/// Project-wide language-server management: one primary server per language plus any number of additional
/// ones, started on first use, and the diagnostics of every file.
class LspManager : public QObject {
    Q_OBJECT

public:
    explicit LspManager(QObject* parent = nullptr);
    static QString bundledPythonServer();
    ~LspManager() override;

    /// 換專案：停掉所有伺服器並清掉診斷 / Switch project: stop every server and clear diagnostics.
    void setProjectRoot(const QString& root);
    void setProject(const ProjectLayout& project);
    /// 遠端專案或 Dev Container 的 Python 語言伺服器指令與它的環境；空的就用本機的 / The Python server command of a remote
    /// project or Dev Container with its environment; empty means the local one.
    void setRemotePythonServer(const QStringList& command,
                               const QProcessEnvironment& environment = QProcessEnvironment(QProcessEnvironment::InheritFromParent));
    QString projectRoot() const { return project_.root(); }

    /// 專案直譯器的來源；啟動 Python 伺服器時才問，所以重新啟動一定拿到目前的選擇。
    /// Where the project's interpreter comes from. It is asked whenever a Python server starts, so a restart always
    /// sees the current choice.
    void setPythonInterpreterSource(std::function<QString()> source) { interpreterSource_ = std::move(source); }
    /// 直譯器和 Python 伺服器啟動時不同就重新啟動它 / Restart the Python server when the interpreter differs from the one it started with.
    void refreshPythonInterpreter();

    /// 某語言的伺服器；需要時啟動，沒有可用的伺服器時回傳空指標。
    /// The server for a language, started when needed; null when no server is available.
    LspClient* clientFor(const QString& languageId);

    /// 主要伺服器以外的一個附加伺服器（ruff、ESLint、Tailwind…）/ One additional server besides the primary (ruff,
    /// ESLint, Tailwind…).
    struct ExtraServer {
        QString id;
        LspClient* client = nullptr;
        bool formatting = false;
    };

    /// 啟動某語言所有條件成立的附加伺服器（每種語言可有任意多個），回傳已啟動的。它們的診斷和主要伺服器的
    /// 合併，像 PyCharm 同時有型別檢查與 PEP 8 檢查。
    /// Start every additional server of a language whose conditions hold (any number per language) and return
    /// those running. Their diagnostics are merged with the primary server's, as PyCharm shows type checks and
    /// PEP 8 checks together.
    /// 編輯器等候 linterStarted，查詢則需要立即取得清單。
    /// Editors can wait for linterStarted. Queries need the complete list immediately.
    void discoverExtraServers(const QString& languageId);
    QList<ExtraServer> ensureExtraServers(const QString& languageId);
    /// 已啟動的附加伺服器，不會啟動新的 / The additional servers already running; never starts one.
    QList<ExtraServer> extraServers(const QString& languageId) const;
    /// 相容舊呼叫：啟動附加伺服器並回傳第一個，沒有時回傳空指標。
    /// For older callers: start the additional servers and return the first, or null when there is none.
    LspClient* linterFor(const QString& languageId);

    /// 重新啟動所有伺服器（也會重試之前找不到或當掉的）/ Restart every server, retrying failed ones.
    void restartAll();

    /// 是否檢查整個專案，包含沒有開啟的檔案；預設關閉，因為伺服器要把整個專案留在記憶體裡。
    /// Whether the whole project is checked, unopened files included. Off by default: the server keeps the whole project in
    /// memory for it.
    static bool checksWholeProject();
    void setChecksWholeProject(bool enabled);

    /// 專案檔案在磁碟上變了，告訴每個伺服器 / Project files changed on disk: tell every server.
    void reportFileChanges(const ProjectChanges& changes);

    QList<Diagnostic> diagnostics(const QString& path) const;
    /// 所有有診斷的檔案（原始路徑）/ Every file that has diagnostics, by its original path.
    QStringList diagnosedPaths() const;
    QString statusText() const;

signals:
    void diagnosticsChanged(const QString& path);
    void clientStarted(const QString& languageId, je::LspClient* client);
    void linterStarted(const QString& languageId, je::LspClient* client);
    void statusChanged(const QString& text);
    void log(const QString& text);
    void notification(const je::Notification& message);
    /// 某個伺服器要求套用編輯（workspace/applyEdit）/ A server asks for edits to be applied (workspace/applyEdit).
    void workspaceEditRequested(const je::WorkspaceEdits& edits, je::WorkspaceEditReply reply);

private:
    void stopAll();
    QStringList resolveCommand(const QString& languageId) const;
    void startExtraServers(const QString& languageId, const LspPlan& plan);
    void cancelDiscovery();
    void restartExtraServers(const QStringList& folders);
    void restartPrimary(const QString& languageId);
    QString pythonInterpreter() const;
    /// extraId 空白是主要伺服器 / An empty extraId means the primary server.
    LspClient* startClient(const QString& languageId, const QStringList& command, const QString& extraId);
    void onClientStopped(const QString& languageId, LspClient* client, const QString& extraId, bool crashed);
    void publishDiagnostics(LspClient* client, const QString& path, const QJsonArray& array, int version, const QString& serverKey);
    void storeDiagnostics(const QString& path, QList<Diagnostic> items, const QString& serverKey);
    void watchWholeProject(LspClient* client, const QString& serverKey);
    /// 伺服器停了，它對沒開啟的檔案的結果就不再更新 / A stopped server no longer updates its results for unopened files.
    void clearProjectDiagnostics(const QString& serverKey);
    bool isOpenInEditor(const QString& path) const;

    ProjectLayout project_;
    QStringList remotePythonServer_;
    QProcessEnvironment remoteEnvironment_{QProcessEnvironment::InheritFromParent};
    std::function<QString()> interpreterSource_;
    /// 目前的 Python 伺服器啟動時收到的直譯器 / The interpreter the running Python server was given.
    QString startedInterpreter_;
    QHash<QString, LspClient*> clients_;
    QHash<QString, QString> unavailable_;
    /// 路徑鍵 → 語言與伺服器識別 → 診斷 / Path key → language and server id → diagnostics.
    QHash<QString, QHash<QString, QList<Diagnostic>>> diagnostics_;
    QHash<QString, QList<ExtraServer>> extras_;
    /// 語言 → 找不到或當掉的附加伺服器 / Language → additional servers not found or crashed.
    QHash<QString, QSet<QString>> extrasUnavailable_;
    /// 已解析過附加伺服器的語言 / The languages whose additional servers were resolved.
    QSet<QString> extrasResolved_;
    QHash<QString, std::shared_ptr<std::atomic_bool>> discoveries_;
    QHash<LspClient*, QHash<QString, quint64>> pendingDiagnostics_;
    quint64 publication_ = 0;
    QHash<QString, QString> diagnosticPaths_;
};

}  // namespace je
