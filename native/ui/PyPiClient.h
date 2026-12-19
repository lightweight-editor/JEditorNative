#pragma once

#include "core/PythonPackages.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

#include <optional>

class QProcess;

namespace je {

/// 經系統的 curl 查 PyPI JSON API（編輯器不載入網路模組）。最多同時跑幾支 curl，其餘排隊；使用者正在看的
/// 排在背景檢查更新的前面。解析在工作執行緒；結果整個工作階段共用，查無此專案也記住。
/// Looks up the PyPI JSON API through the system curl (the editor loads no network module). A few curl
/// processes run at once and the rest wait; what the user is looking at goes ahead of a background update
/// check. Parsing runs on a worker; results, including unknown projects, are shared for the whole session.
class PyPiClient : public QObject {
    Q_OBJECT

public:
    enum class Priority { Background, Interactive };

    /// curlCommand 空白時用系統的 curl；測試可給替身程式（查詢參數接在後面）。
    /// An empty curlCommand uses the system curl; tests may pass a stand-in (the lookup arguments follow it).
    explicit PyPiClient(const QString& projectRoot, QStringList curlCommand = {}, QObject* parent = nullptr);
    ~PyPiClient() override;

    /// 查一個專案；已有結果或已在查時什麼都不做 / Look up one project; nothing happens when it is known or pending.
    void request(const QString& name, Priority priority);
    /// 放棄還沒開始的背景查詢 / Drop the background lookups that have not started.
    void cancelBackground();

    std::optional<PyPiProject> project(const QString& name) const;
    bool isMissing(const QString& name) const;
    bool isPending(const QString& name) const;

    /// 清掉工作階段的快取（測試用）/ Clear the session cache (for tests).
    static void clearSessionCache();

signals:
    /// key 是正規化名稱；之後 project() 有結果或 isMissing() 為真 / key is the normalised name; project() now has it
    /// or isMissing() is true.
    void fetched(const QString& key);
    void failed(const QString& key, const QString& error);

private:
    void resolveCurl();
    void startNext();
    void launch(const QString& key);
    void finishProcess(const QString& key, QProcess* process, int exitCode);
    void parse(const QString& key, const QByteArray& body);

    QString projectRoot_;
    QStringList curl_;
    bool curlResolved_ = false;
    bool resolving_ = false;
    QStringList queue_;
    QSet<QString> inFlight_;
    QHash<QString, QProcess*> processes_;
};

}  // namespace je
