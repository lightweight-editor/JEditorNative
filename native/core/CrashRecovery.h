#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <memory>
#include <optional>

class QLockFile;

namespace je {

/// 一份未存檔內容的備份 / A backup of one document's unsaved text.
struct RecoveredDocument {
    /// 備份檔本身；還原或捨棄之後刪除 / The backup file itself, deleted once restored or discarded.
    QString file;
    QString path;
    QString text;
    QDateTime time;
    /// 備份之後，磁碟上的檔案又被改過 / The file on disk changed after the backup was made.
    bool changedOnDisk = false;
};

/// 執行期間未存檔內容的備份，放在 <設定資料夾>/recovery/<隨機名稱>/。正常結束時整個刪除；程式當掉或電腦斷電時會留下來，
/// 下次啟動由 collectAbandonedBackups 找到。第一次備份時才建立資料夾，寫檔都在背景依序進行。
/// Backups of unsaved text while the program runs, in <config folder>/recovery/<random name>/. A normal exit deletes
/// them all; after a crash or a power cut they stay, and collectAbandonedBackups finds them at the next start. The
/// folder is made with the first backup, and writes run in order on a worker.
class RecoverySession {
public:
    /// 更長的文字不備份：每次備份都要寫出整份內容 / Longer texts are not backed up, since each backup writes the whole text.
    static constexpr qsizetype kMaxChars = 4 * 1024 * 1024;

    explicit RecoverySession(QString baseDirectory);
    ~RecoverySession();
    RecoverySession(const RecoverySession&) = delete;
    RecoverySession& operator=(const RecoverySession&) = delete;

    void store(const QString& path, const QString& text);
    /// 存檔了、復原到原樣或捨棄了變更 / The document was saved, undone to its saved state, or its changes were discarded.
    void discard(const QString& path);
    /// 等排隊中的寫檔做完（測試用）/ Wait for queued writes, for tests.
    static void waitForWrites();

private:
    struct Folder;
    std::shared_ptr<Folder> folder_;
};

/// 收集已經不在執行的工作階段留下的備份，新的在前。先移到 recovery/pending/，使用者決定之前一直留著。會讀寫磁碟，要在工作
/// 執行緒呼叫。
/// Collect the backups left by sessions that no longer run, newest first. They move to recovery/pending/ and stay there
/// until the user decides. Touches the disk: call it on a worker.
QList<RecoveredDocument> collectAbandonedBackups(const QString& baseDirectory);

/// 使用者決定之後刪除備份檔 / Delete backup files once the user has decided.
void removeBackups(const QList<RecoveredDocument>& documents);

}  // namespace je
