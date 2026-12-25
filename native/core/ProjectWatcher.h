#pragma once

#include <QObject>
#include <QString>

#include <memory>

class QTimer;

namespace je {

/// 專案資料夾裡有任何動靜時通知一次，不說是哪個檔案；真正改了什麼由 FileIndex::detectChanges 比對。
/// 內建終端機裡的程式改檔時視窗不會失去焦點，所以不能只靠切回視窗的時候檢查。
/// Says that something moved inside the project folder, not which file; FileIndex::detectChanges finds out what. A
/// program in the built-in terminal changes files without the window losing focus, so checking on activation is not enough.
///
/// Windows 用一個監看整棵樹的通知把手，Linux 用 inotify；其他平台不支援，靠切回視窗時檢查。
/// Windows uses one change notification handle for the whole tree and Linux uses inotify; elsewhere it is unsupported and
/// the check on activation has to do.
class ProjectWatcher final : public QObject {
    Q_OBJECT

public:
    /// 安靜多久才通知，以及一直有動靜時最多等多久 / How long it must be quiet, and the longest wait while it is not.
    static constexpr int kQuietMs = 500;
    static constexpr int kLongestWaitMs = 3000;

    explicit ProjectWatcher(QObject* parent = nullptr);
    ~ProjectWatcher() override;

    /// 空字串停止監看 / An empty root stops watching.
    void setRoot(const QString& root);
    bool isWatching() const { return platform_ != nullptr; }

signals:
    void activity();

private:
    class Platform;

    void touched();

    std::unique_ptr<Platform> platform_;
    QTimer* quiet_;
    QTimer* longest_;
};

}  // namespace je
