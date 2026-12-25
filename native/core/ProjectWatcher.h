#pragma once

#include "core/ProjectScan.h"

#include <QObject>
#include <QSet>
#include <QString>

#include <memory>
#include <vector>

class QTimer;

namespace je {

/// 專案資料夾裡有動靜時通知一次，並記下是哪些路徑，讓 FileIndex 只看那些。略過的與排除的資料夾不算。
/// 內建終端機裡的程式改檔時視窗不會失去焦點，所以不能只靠切回視窗的時候檢查。
/// Says that something moved inside the project's folders and keeps which paths, so that FileIndex looks only at those. Skipped and
/// excluded folders do not count. A program in the built-in terminal changes files without the window losing focus, so checking on
/// activation is not enough.
///
/// Windows 監看整棵樹，Linux 用 inotify；其他平台不支援，靠切回視窗時檢查。
/// Windows watches the whole tree and Linux uses inotify; elsewhere it is unsupported and the check on activation has to do.
class ProjectWatcher final : public QObject {
    Q_OBJECT

public:
    /// 安靜多久才通知，以及一直有動靜時最多等多久 / How long it must be quiet, and the longest wait while it is not.
    static constexpr int kQuietMs = 500;
    static constexpr int kLongestWaitMs = 3000;
    /// 比這更多就不逐一記，改成全部比對 / Beyond this many they are no longer kept one by one, and everything is compared.
    static constexpr qsizetype kMaxPaths = 20000;

    explicit ProjectWatcher(QObject* parent = nullptr);
    ~ProjectWatcher() override;

    /// 沒有根目錄時停止監看 / Without a root it stops watching.
    void setLayout(const ProjectLayout& layout);
    bool isWatching() const;
    /// 上次問過之後有動靜的路徑，包含還沒通知的 / The paths touched since it was last asked, also those not announced yet.
    TouchedPaths take();

signals:
    void activity();

private:
    class Platform;

    /// 平台回報的動靜；appeared 是剛出現的 / What a platform reports. appeared: it was not there before.
    void touched(const QString& folder, const QString& name, bool appeared);
    /// 不知道漏了什麼 / Something was missed, and nobody knows what.
    void missed();
    void announce();
    bool counts(const QString& folder, const QString& name);

    ProjectLayout layout_;
    std::vector<std::unique_ptr<Platform>> platforms_;
    /// 依發生的順序；known_ 用來略過重複的 / In the order they happened, with known_ to leave out repeats.
    QStringList paths_;
    QSet<QString> known_;
    bool isIncomplete_ = false;
    /// 動靜通常一連串都在同一個資料夾 / Runs of activity are mostly in one folder.
    QString lastFolder_;
    bool lastCounts_ = false;
    QTimer* quiet_;
    QTimer* longest_;
};

}  // namespace je
