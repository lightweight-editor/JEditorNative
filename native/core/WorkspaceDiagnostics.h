#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QString>

namespace je {

class LspClient;

/// 以 workspace/diagnostic 取得整個專案的問題，包含沒有開啟的檔案。伺服器會把請求留著，有變動才回答，所以閒置時不花 CPU。
/// Pulls the problems of the whole project, unopened files included, with workspace/diagnostic. The server holds a request
/// until something changes, so nothing runs while idle.
class WorkspaceDiagnostics : public QObject {
    Q_OBJECT

public:
    WorkspaceDiagnostics(LspClient* client, QObject* parent);

    /// 伺服器能不能檢查整個專案 / Whether the server can check a whole project.
    static bool supportedBy(const LspClient& client);
    void start();
    /// 測試用：兩次請求之間的間隔 / The pause between two requests, for tests.
    void setPause(int milliseconds) { pauseMs_ = milliseconds; }

signals:
    void reported(const QString& path, const QJsonArray& diagnostics);

private:
    void pull();
    void take(const QJsonValue& report);

    QPointer<LspClient> client_;
    QString token_;
    /// URI → 上次的結果編號，伺服器據此只回答有變的檔案 / URI → the last result id, so the server answers only what changed.
    QHash<QString, QString> results_;
    int pauseMs_;
    int failures_ = 0;
};

}  // namespace je
