#include "core/LogState.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QTimeZone>

#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace je {

namespace {

// 大部分的最後一筆很短，讀一點就夠；帶著整段輸出的才往前多讀 / Most last entries are short, so little is read first and more only for those with a whole output.
constexpr qint64 kFirstTailBytes = 4 * 1024;
constexpr qint64 kLastTailBytes = 1024 * 1024;
constexpr qint64 kTailStep = 16;
// 變更時間比修改時間晚這麼多，就是寫了東西卻沒有更新修改時間 / This much between the two means that something was written without a new modification time.
constexpr qint64 kSlackMs = 60 * 1000;
constexpr qint64 kRestedMs = 24 * 60 * 60 * 1000;
constexpr qint64 kAskRestedMs = 60 * 1000;

struct FileState {
    qint64 size = 0;
    qint64 written = 0;
    /// 內容或屬性變更的時間；搬移也算，所以只用來懷疑，不當成答案 / When content or attributes changed. A move counts too, so it raises doubt and is not the answer.
    qint64 changed = 0;
};

struct Known {
    LogState listed;
    LogState current;
    qint64 askedAt = 0;
};

#ifdef Q_OS_WIN
qint64 fromFileTime(const LARGE_INTEGER& time) {
    constexpr qint64 kPerMs = 10'000;
    constexpr qint64 kEpochMs = 11'644'473'600'000;
    return time.QuadPart > 0 ? time.QuadPart / kPerMs - kEpochMs : 0;
}

std::optional<FileState> askFile(const QFileInfo& file) {
    const std::wstring path = QDir::toNativeSeparators(file.filePath()).toStdWString();
    const HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    FILE_BASIC_INFO times{};
    FILE_STANDARD_INFO sizes{};
    const bool known = GetFileInformationByHandleEx(handle, FileBasicInfo, &times, sizeof(times)) != 0
                       && GetFileInformationByHandleEx(handle, FileStandardInfo, &sizes, sizeof(sizes)) != 0;
    CloseHandle(handle);
    return known ? std::optional(FileState{sizes.EndOfFile.QuadPart, fromFileTime(times.LastWriteTime), fromFileTime(times.ChangeTime)}) : std::nullopt;
}
#else
std::optional<FileState> askFile(const QFileInfo& file) {
    return FileState{file.size(), file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch(), file.metadataChangeTime(QTimeZone::UTC).toMSecsSinceEpoch()};
}
#endif

std::optional<qint64> lastEntryIn(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
        return std::nullopt;
    }
    const qint64 size = file.size();
    for (qint64 bytes = kFirstTailBytes; bytes <= kLastTailBytes; bytes *= kTailStep) {
        if (!file.seek(std::max<qint64>(size - bytes, 0))) {
            return std::nullopt;
        }
        if (const std::optional<qint64> time = lastEntryTime(file.read(bytes)); time || bytes >= size) {
            return time;
        }
    }
    return std::nullopt;
}

LogState stateOf(const QFileInfo& file, const LogState& listed, const std::optional<LogState>& before) {
    const std::optional<FileState> asked = askFile(file);
    if (!asked) {
        return listed;
    }
    if (asked->changed - asked->written <= kSlackMs) {
        return {asked->size, asked->written};
    }
    // 沒有變長就沒有新的一筆 / What did not grow has no new entry.
    const std::optional<qint64> last = before && before->size == asked->size ? before->modified : lastEntryIn(file.filePath());
    return {asked->size, last.value_or(asked->changed)};
}

}  // namespace

std::optional<qint64> lastEntryTime(const QByteArray& tail) {
    static const QByteArray field = QByteArrayLiteral("\"timestamp\":\"");
    // 正在寫的那一行可能只有一半，就看前一個 / The line being written may be half there, in which case the one before counts.
    for (qsizetype at = tail.lastIndexOf(field); at >= 0; at = at > 0 ? tail.lastIndexOf(field, at - 1) : -1) {
        const qsizetype begin = at + field.size();
        const qsizetype end = tail.indexOf('"', begin);
        const QDateTime time = end < 0 ? QDateTime() : QDateTime::fromString(QString::fromLatin1(tail.sliced(begin, end - begin)), Qt::ISODateWithMs);
        if (time.isValid()) {
            return time.toMSecsSinceEpoch();
        }
    }
    return std::nullopt;
}

LogState currentLogState(const QFileInfo& file) {
    static QMutex mutex;
    static QHash<QString, Known> all;
    const LogState listed{file.size(), file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()};
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString path = file.filePath();
    std::optional<LogState> before;
    {
        const QMutexLocker lock(&mutex);
        if (const auto known = all.constFind(path); known != all.cend()) {
            before = known->current;
            if (known->listed == listed && now - before->modified > kRestedMs && now - known->askedAt < kAskRestedMs) {
                return *before;
            }
        }
    }
    const LogState current = stateOf(file, listed, before);
    const QMutexLocker lock(&mutex);
    all.insert(path, {listed, current, now});
    return current;
}

}  // namespace je
