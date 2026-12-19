#pragma once

#include "core/LspTypes.h"
#include "core/ProjectLayout.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

namespace je {

class LspClient;

/// 專案層級的語言伺服器管理：每種語言一個伺服器，用到時才啟動，並保存各檔案的診斷。
/// Project-wide language-server management: one server per language, started on first use, plus
/// the diagnostics of every file.
class LspManager : public QObject {
    Q_OBJECT

public:
    explicit LspManager(QObject* parent = nullptr);
    static QString bundledPythonServer();
    ~LspManager() override;

    /// 換專案：停掉所有伺服器並清掉診斷 / Switch project: stop every server and clear diagnostics.
    void setProjectRoot(const QString& root);
    void setProject(const ProjectLayout& project);
    /// 遠端專案的 Python 語言伺服器指令（經 SSH 在遠端執行）；空的就用本機的 / The Python server command for a remote
    /// project, run over SSH on the remote; empty means the local one.
    void setRemotePythonServer(const QStringList& command);
    QString projectRoot() const { return project_.root(); }

    /// 某語言的伺服器；需要時啟動，沒有可用的伺服器時回傳空指標。
    /// The server for a language, started when needed; null when no server is available.
    LspClient* clientFor(const QString& languageId);

    /// 某語言的第二個、只做檢查的伺服器（Python 預設 ruff server）；沒有或停用時回傳空指標。
    /// 它的診斷和主要伺服器的合併，像 PyCharm 同時有型別檢查與 PEP 8 檢查。
    /// The second, linting-only server of a language (ruff server for Python by default); null when
    /// there is none or it is turned off. Its diagnostics are merged with the primary server's, as
    /// PyCharm shows type checks and PEP 8 checks together.
    LspClient* linterFor(const QString& languageId);

    /// 重新啟動所有伺服器（也會重試之前找不到或當掉的）/ Restart every server, retrying failed ones.
    void restartAll();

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
    /// 某個伺服器要求套用編輯（workspace/applyEdit）/ A server asks for edits to be applied (workspace/applyEdit).
    void workspaceEditRequested(const je::WorkspaceEdits& edits, je::WorkspaceEditReply reply);

private:
    void stopAll();
    QStringList resolveCommand(const QString& languageId) const;
    QStringList resolveLinterCommand(const QString& languageId) const;
    LspClient* startClient(const QString& languageId, const QStringList& command, bool linter);
    void storeDiagnostics(const QString& path, const QJsonArray& array, bool linter);

    ProjectLayout project_;
    QStringList remotePythonServer_;
    QHash<QString, LspClient*> clients_;
    QHash<QString, QString> unavailable_;
    QHash<QString, QList<Diagnostic>> diagnostics_;
    QHash<QString, QList<Diagnostic>> linterDiagnostics_;
    QHash<QString, LspClient*> linters_;
    QSet<QString> lintersUnavailable_;
    QHash<QString, QString> diagnosticPaths_;
};

}  // namespace je
