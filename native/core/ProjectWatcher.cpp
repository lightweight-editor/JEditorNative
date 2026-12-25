#include "core/ProjectWatcher.h"

#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <algorithm>
#include <array>
#include <utility>

#ifdef Q_OS_WIN
#include <QRegularExpression>
#include <QWinEventNotifier>

#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QSocketNotifier>

#include <sys/inotify.h>
#include <unistd.h>
#endif

namespace je {

#ifdef Q_OS_WIN

class ProjectWatcher::Platform {
public:
    Platform(const QString& root, const ProjectLayout&, ProjectWatcher* watcher)
        : root_(root.endsWith(u'/') ? root.chopped(1) : root), watcher_(watcher), event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          folder_(CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(root).utf16()), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr)) {
        listen();
        if (isListening_) {
            notifier_ = std::make_unique<QWinEventNotifier>(event_);
            QObject::connect(notifier_.get(), &QWinEventNotifier::activated, notifier_.get(), [this] { drain(); });
        }
    }

    ~Platform() {
        notifier_.reset();
        if (isListening_) {
            // 系統還會寫進緩衝區，要等它放手才能釋放 / The system may still write into the buffer, which can be freed only once it lets go.
            DWORD bytes = 0;
            CancelIoEx(folder_, &pending_);
            GetOverlappedResult(folder_, &pending_, &bytes, TRUE);
        }
        if (folder_ != INVALID_HANDLE_VALUE) {
            CloseHandle(folder_);
        }
        CloseHandle(event_);
    }

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    bool isWatching() const { return isListening_; }
    bool coversEverything() const { return true; }

    void drain() {
        // 有上限，別的程式一直寫也不會卡住視窗 / Limited, so that a program that never stops writing cannot hold up the window.
        for (int round = 0; round < kMaxRounds && isListening_ && WaitForSingleObject(event_, 0) == WAIT_OBJECT_0; ++round) {
            DWORD bytes = 0;
            const bool succeeded = GetOverlappedResult(folder_, &pending_, &bytes, FALSE) != 0;
            // 先繼續聽再處理，才不會漏 / Listening goes on before the results are read, so that nothing is missed.
            std::swap(buffer_, read_);
            isListening_ = false;
            if (succeeded) {
                listen();
            }
            // 資料夾被刪掉後不再聽，才不會空轉 / Once the folder is deleted it stops listening instead of spinning.
            if (!isListening_) {
                notifier_->setEnabled(false);
            }
            if (!succeeded || bytes == 0) {
                watcher_->missed();
            } else {
                report();
            }
        }
    }

private:
    static constexpr int kMaxRounds = 16;
    // 網路磁碟最多接受 64 KB / Network drives accept 64 KB at most.
    static constexpr std::size_t kBufferBytes = 64 * 1024;
    using Buffer = std::vector<DWORD>;

    void listen() {
        constexpr DWORD kFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
        pending_ = {};
        pending_.hEvent = event_;
        isListening_ = folder_ != INVALID_HANDLE_VALUE && event_ != nullptr
                       && ReadDirectoryChangesW(folder_, buffer_.data(), static_cast<DWORD>(kBufferBytes), TRUE, kFilter, nullptr, &pending_, nullptr) != 0;
    }

    void report() {
        static const QRegularExpression shortName(QStringLiteral("~\\d"));
        const char* at = reinterpret_cast<const char*>(read_.data());
        for (;;) {
            const auto* change = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(at);
            QString name = QString::fromWCharArray(change->FileName, static_cast<qsizetype>(change->FileNameLength / sizeof(WCHAR)));
            name.replace(u'\\', u'/');
            const qsizetype slash = name.lastIndexOf(u'/');
            // 用 8.3 短檔名開的檔案，回報的也可能是短檔名，和清單對不上
            // A file opened by its short 8.3 name may be reported by that name, which the list does not know.
            if (name.contains(u'~') && name.contains(shortName)) {
                watcher_->missed();
            } else {
                watcher_->touched(slash < 0 ? root_ : root_ + u'/' + name.first(slash), name.sliced(slash + 1),
                                  change->Action == FILE_ACTION_ADDED || change->Action == FILE_ACTION_RENAMED_NEW_NAME);
            }
            if (change->NextEntryOffset == 0) {
                return;
            }
            at += change->NextEntryOffset;
        }
    }

    QString root_;
    ProjectWatcher* watcher_;
    HANDLE event_;
    HANDLE folder_;
    OVERLAPPED pending_{};
    Buffer buffer_ = Buffer(kBufferBytes / sizeof(DWORD));
    Buffer read_ = Buffer(kBufferBytes / sizeof(DWORD));
    bool isListening_ = false;
    std::unique_ptr<QWinEventNotifier> notifier_;
};

#elif defined(Q_OS_LINUX)

class ProjectWatcher::Platform {
public:
    Platform(const QString& root, const ProjectLayout& layout, ProjectWatcher* watcher)
        : layout_(layout), watcher_(watcher), descriptor_(inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) {
        if (!isWatching()) {
            return;
        }
        add(root);
        notifier_ = std::make_unique<QSocketNotifier>(descriptor_, QSocketNotifier::Read);
        QObject::connect(notifier_.get(), &QSocketNotifier::activated, notifier_.get(), [this] { drain(); });
    }

    ~Platform() {
        notifier_.reset();
        if (isWatching()) {
            close(descriptor_);
        }
    }

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    bool isWatching() const { return descriptor_ >= 0; }
    bool coversEverything() const { return coversEverything_; }

    void drain() {
        constexpr size_t kBufferBytes = 16 * 1024;
        alignas(inotify_event) std::array<char, kBufferBytes> buffer{};
        ssize_t length = 0;
        while ((length = read(descriptor_, buffer.data(), buffer.size())) > 0) {
            for (ssize_t at = 0; at < length;) {
                const auto* event = reinterpret_cast<const inotify_event*>(buffer.data() + at);
                at += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
                handle(*event);
            }
        }
    }

private:
    // inotify 不監看子資料夾，要逐一加入；太多時停在上限，剩下的靠偶爾全部比對
    // inotify does not cover subfolders, so each is added. Past the limit, comparing everything now and then has to do.
    static constexpr int kMaxFolders = 4096;
    static constexpr uint32_t kMask = IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ONLYDIR | IN_DONT_FOLLOW;

    void add(const QString& root) {
        QStringList pending{root};
        while (!pending.isEmpty()) {
            if (folders_.size() >= kMaxFolders) {
                coversEverything_ = false;
                return;
            }
            const QString folder = pending.takeLast();
            const int watch = inotify_add_watch(descriptor_, QFile::encodeName(folder).constData(), kMask);
            if (watch < 0) {
                coversEverything_ = false;
                continue;
            }
            folders_.insert(watch, folder);
            QDirIterator entries(folder, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks);
            while (entries.hasNext()) {
                const QString path = entries.nextFileInfo().absoluteFilePath();
                if (folderRole(layout_, path)) {
                    pending.append(path);
                }
            }
        }
    }

    void handle(const inotify_event& event) {
        if ((event.mask & IN_Q_OVERFLOW) != 0) {
            watcher_->missed();
            return;
        }
        const QString folder = folders_.value(event.wd);
        if ((event.mask & IN_IGNORED) != 0) {
            folders_.remove(event.wd);
            return;
        }
        const QString name = event.len > 0 ? QFile::decodeName(event.name) : QString();
        if (folder.isEmpty() || name.isEmpty()) {
            return;
        }
        const bool appeared = (event.mask & (IN_CREATE | IN_MOVED_TO)) != 0;
        const QString path = folder + u'/' + name;
        if (appeared && (event.mask & IN_ISDIR) != 0 && folderRole(layout_, path)) {
            add(path);
        }
        watcher_->touched(folder, name, appeared);
    }

    ProjectLayout layout_;
    ProjectWatcher* watcher_;
    int descriptor_ = -1;
    bool coversEverything_ = true;
    QHash<int, QString> folders_;
    std::unique_ptr<QSocketNotifier> notifier_;
};

#else

class ProjectWatcher::Platform {
public:
    Platform(const QString&, const ProjectLayout&, ProjectWatcher*) {}
    bool isWatching() const { return false; }
    bool coversEverything() const { return false; }
    void drain() {}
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

void ProjectWatcher::setLayout(const ProjectLayout& layout) {
    quiet_->stop();
    longest_->stop();
    platforms_.clear();
    paths_.clear();
    known_.clear();
    isIncomplete_ = false;
    lastFolder_.clear();
    layout_ = layout;
    const QStringList roots = layout.roots();
    for (const QString& root : roots) {
        platforms_.push_back(std::make_unique<Platform>(root, layout, this));
    }
}

bool ProjectWatcher::isWatching() const {
    return !platforms_.empty() && std::all_of(platforms_.cbegin(), platforms_.cend(), [](const auto& each) { return each->isWatching(); });
}

TouchedPaths ProjectWatcher::take() {
    for (const auto& platform : platforms_) {
        platform->drain();
    }
    quiet_->stop();
    longest_->stop();
    const bool isCovered = isWatching() && std::all_of(platforms_.cbegin(), platforms_.cend(), [](const auto& each) { return each->coversEverything(); });
    known_.clear();
    return {std::exchange(paths_, {}), std::exchange(isIncomplete_, false) || !isCovered};
}

bool ProjectWatcher::counts(const QString& folder, const QString& name) {
    if (folder != lastFolder_) {
        lastFolder_ = folder;
        lastCounts_ = folderRole(layout_, folder).has_value();
    }
    if (!lastCounts_) {
        return false;
    }
    // 裡面有動靜時，略過的資料夾自己也會被回報；同名的檔案仍然算 / A skipped folder is reported itself when something in it moves, while a file
    // of that name still counts.
    const QString path = folder + u'/' + name;
    return !(isIgnoredDirectory(name) && QFileInfo(path).isDir()) && layout_.roleAt(path) != FolderRole::Excluded;
}

void ProjectWatcher::touched(const QString& folder, const QString& name, bool appeared) {
    if (!counts(folder, name)) {
        return;
    }
    if (paths_.size() >= kMaxPaths) {
        missed();
        return;
    }
    const QString path = folder + u'/' + name + (appeared ? QStringLiteral("/") : QString());
    if (!isIncomplete_ && !known_.contains(path)) {
        known_.insert(path);
        paths_.append(path);
    }
    announce();
}

void ProjectWatcher::missed() {
    isIncomplete_ = true;
    paths_.clear();
    known_.clear();
    announce();
}

void ProjectWatcher::announce() {
    quiet_->start();
    if (!longest_->isActive()) {
        longest_->start();
    }
}

}  // namespace je
