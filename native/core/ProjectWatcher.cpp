#include "core/ProjectWatcher.h"

#include "core/FileIndex.h"

#include <QDir>
#include <QTimer>

#include <functional>

#ifdef Q_OS_WIN
#include <QWinEventNotifier>

#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSocketNotifier>

#include <array>

#include <sys/inotify.h>
#include <unistd.h>
#endif

namespace je {

#ifdef Q_OS_WIN

class ProjectWatcher::Platform {
public:
    Platform(const QString& root, std::function<void()> touched) : touched_(std::move(touched)) {
        constexpr DWORD kFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE
                                  | FILE_NOTIFY_CHANGE_LAST_WRITE;
        handle_ = FindFirstChangeNotificationW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(root).utf16()), TRUE, kFilter);
        if (!isValid()) {
            return;
        }
        notifier_ = std::make_unique<QWinEventNotifier>(handle_);
        QObject::connect(notifier_.get(), &QWinEventNotifier::activated, notifier_.get(), [this] {
            // 資料夾被刪掉後把手會一直處於已通知狀態，停掉才不會空轉
            // After the folder is deleted the handle stays signalled; stopping avoids spinning.
            if (!FindNextChangeNotification(handle_)) {
                notifier_->setEnabled(false);
            }
            touched_();
        });
    }

    ~Platform() {
        notifier_.reset();
        if (isValid()) {
            FindCloseChangeNotification(handle_);
        }
    }

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    bool isValid() const { return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr; }

private:
    std::function<void()> touched_;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::unique_ptr<QWinEventNotifier> notifier_;
};

#elif defined(Q_OS_LINUX)

class ProjectWatcher::Platform {
public:
    Platform(const QString& root, std::function<void()> touched)
        : touched_(std::move(touched)), descriptor_(inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) {
        if (!isValid()) {
            return;
        }
        add(root);
        notifier_ = std::make_unique<QSocketNotifier>(descriptor_, QSocketNotifier::Read);
        QObject::connect(notifier_.get(), &QSocketNotifier::activated, notifier_.get(), [this] { drain(); });
    }

    ~Platform() {
        notifier_.reset();
        if (isValid()) {
            close(descriptor_);
        }
    }

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    bool isValid() const { return descriptor_ >= 0; }

private:
    // inotify 不監看子資料夾，要逐一加入；太多時停在上限，剩下的靠切回視窗時檢查
    // inotify does not cover subfolders, so each is added. Past the limit the check on activation has to do.
    static constexpr int kMaxFolders = 4096;
    static constexpr uint32_t kMask = IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ONLYDIR | IN_DONT_FOLLOW;

    void add(const QString& root) {
        QStringList pending{root};
        while (!pending.isEmpty() && folders_.size() < kMaxFolders) {
            const QString folder = pending.takeLast();
            const int watch = inotify_add_watch(descriptor_, QFile::encodeName(folder).constData(), kMask);
            if (watch < 0) {
                continue;
            }
            folders_.insert(watch, folder);
            QDirIterator entries(folder, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks);
            while (entries.hasNext()) {
                const QFileInfo entry = entries.nextFileInfo();
                if (!isIgnoredDirectory(entry.fileName())) {
                    pending.append(entry.absoluteFilePath());
                }
            }
        }
    }

    void drain() {
        constexpr size_t kBufferBytes = 16 * 1024;
        alignas(inotify_event) std::array<char, kBufferBytes> buffer{};
        bool any = false;
        ssize_t length = 0;
        while ((length = read(descriptor_, buffer.data(), buffer.size())) > 0) {
            for (ssize_t at = 0; at < length;) {
                const auto* event = reinterpret_cast<const inotify_event*>(buffer.data() + at);
                at += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
                any = handle(*event) || any;
            }
        }
        if (any) {
            touched_();
        }
    }

    bool handle(const inotify_event& event) {
        if ((event.mask & IN_IGNORED) != 0) {
            folders_.remove(event.wd);
            return true;
        }
        if ((event.mask & IN_ISDIR) == 0) {
            return true;
        }
        const QString name = event.len > 0 ? QFile::decodeName(event.name) : QString();
        if (isIgnoredDirectory(name)) {
            return false;
        }
        if ((event.mask & (IN_CREATE | IN_MOVED_TO)) != 0 && folders_.contains(event.wd)) {
            add(folders_.value(event.wd) + u'/' + name);
        }
        return true;
    }

    std::function<void()> touched_;
    int descriptor_ = -1;
    QHash<int, QString> folders_;
    std::unique_ptr<QSocketNotifier> notifier_;
};

#else

class ProjectWatcher::Platform {
public:
    Platform(const QString&, const std::function<void()>&) {}
    bool isValid() const { return false; }
};

#endif

ProjectWatcher::ProjectWatcher(QObject* parent) : QObject(parent), quiet_(new QTimer(this)), longest_(new QTimer(this)) {
    quiet_->setSingleShot(true);
    quiet_->setInterval(kQuietMs);
    longest_->setSingleShot(true);
    longest_->setInterval(kLongestWaitMs);
    for (QTimer* timer : {quiet_, longest_}) {
        connect(timer, &QTimer::timeout, this, [this] {
            quiet_->stop();
            longest_->stop();
            emit activity();
        });
    }
}

ProjectWatcher::~ProjectWatcher() = default;

void ProjectWatcher::setRoot(const QString& root) {
    quiet_->stop();
    longest_->stop();
    platform_.reset();
    if (root.isEmpty()) {
        return;
    }
    auto platform = std::make_unique<Platform>(root, [this] { touched(); });
    if (platform->isValid()) {
        platform_ = std::move(platform);
    }
}

void ProjectWatcher::touched() {
    quiet_->start();
    if (!longest_->isActive()) {
        longest_->start();
    }
}

}  // namespace je
