#pragma once

#include "core/UpdateCheck.h"

#include <QObject>
#include <QPointer>
#include <QStringList>

class QProcess;

namespace je {

/// 查詢 GitHub 上有沒有新版本，有的話發一則通知；不下載也不安裝。自動檢查一天最多一次，只有發行版會做，
/// 設定 updates/check 可以關掉。連線經由系統的 curl，編輯器不載入網路模組。
/// Asks GitHub whether a newer version exists and posts a notification if so; it downloads and installs nothing. The
/// automatic check runs at most once a day, only in released builds, and updates/check turns it off. It goes through
/// the system's curl, so the editor loads no network module.
class UpdateChecker final : public QObject {
    Q_OBJECT

public:
    static constexpr char kEnabledKey[] = "updates/check";
    static constexpr char kLastCheckKey[] = "updates/lastCheck";
    static constexpr char kSkippedKey[] = "updates/skipped";

    /// curlCommand 空白時用系統的 curl；測試可給替身程式 / An empty curlCommand uses the system's curl; tests pass a stand-in.
    UpdateChecker(QString currentVersion, QObject* parent, QStringList curlCommand = {});
    ~UpdateChecker() override;

    /// 啟動後過一會兒檢查一次；不該檢查時什麼都不做 / Check once shortly after start-up, or do nothing when it is not due.
    void scheduleAutomaticCheck();
    /// 說明 › 檢查更新：結果一定會說 / Help › Check for Updates, which always reports the outcome.
    void checkNow();

private:
    enum class Mode { Automatic, Explicit };
    bool isDue() const;
    void start(Mode mode);
    void launch(const QStringList& command);
    void finish(const std::optional<ReleaseInfo>& release);
    void report(const QString& text, bool failed);

    QString currentVersion_;
    QStringList curl_;
    QPointer<QProcess> process_;
    Mode mode_ = Mode::Automatic;
    bool running_ = false;
};

}  // namespace je
