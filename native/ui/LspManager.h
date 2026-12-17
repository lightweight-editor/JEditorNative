#pragma once

#include "core/LspTypes.h"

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
    ~LspManager() override;

    /// 換專案：停掉所有伺服器並清掉診斷 / Switch project: stop every server and clear diagnostics.
    void setProjectRoot(const QString& root);
    QString projectRoot() const { return root_; }

    /// 某語言的伺服器；需要時啟動，沒有可用的伺服器時回傳空指標。
    /// The server for a language, started when needed; null when no server is available.
    LspClient* clientFor(const QString& languageId);

    /// 重新啟動所有伺服器（也會重試之前找不到或當掉的）/ Restart every server, retrying failed ones.
    void restartAll();

    QList<Diagnostic> diagnostics(const QString& path) const;
    /// 所有有診斷的檔案（原始路徑）/ Every file that has diagnostics, by its original path.
    QStringList diagnosedPaths() const;
    QString statusText() const;

signals:
    void diagnosticsChanged(const QString& path);
    void clientStarted(const QString& languageId, je::LspClient* client);
    void statusChanged(const QString& text);
    void log(const QString& text);
    /// 某個伺服器要求套用編輯（workspace/applyEdit）/ A server asks for edits to be applied (workspace/applyEdit).
    void workspaceEditRequested(const QHash<QString, QList<je::LspTextEdit>>& edits);

private:
    void stopAll();
    QStringList resolveCommand(const QString& languageId) const;

    QString root_;
    QHash<QString, LspClient*> clients_;
    QHash<QString, QString> unavailable_;
    QHash<QString, QList<Diagnostic>> diagnostics_;
    QHash<QString, QString> diagnosticPaths_;
};

}  // namespace je
