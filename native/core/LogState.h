#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QFileInfo>

#include <optional>

namespace je {

/// 紀錄檔現在的樣子 / A log as it is now.
struct LogState {
    qint64 size = 0;
    /// 最後一筆的時間 / The time of the last entry.
    qint64 modified = 0;

    bool operator==(const LogState&) const = default;
};

/// Codex 整段對話都開著紀錄檔，而且不更新修改時間。Windows 列出資料夾時，還開著的檔案大小也是舊的，所以要問檔案本身，
/// 時間不可信時看最後一筆。會讀磁碟，可以在任何工作執行緒呼叫；很久沒動的檔案每分鐘最多問一次。
/// Codex keeps a log open for the whole conversation and leaves its modification time alone. When Windows lists a folder, the size of an
/// open file is old as well. So the file itself is asked, and where its time cannot be trusted the last entry tells. Reads the disk and may
/// be called on any worker. Files that rested for long are asked once a minute at most.
LogState currentLogState(const QFileInfo& listed);

/// 這段結尾裡最後一個 timestamp 欄位 / The last "timestamp" field in the end of a log.
std::optional<qint64> lastEntryTime(const QByteArray& tail);

}  // namespace je
