#pragma once

#include "core/CrashRecovery.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>

class QTimer;
class QWidget;

namespace je {

class CodeEditor;

/// 一個主視窗的當機復原：編輯後幾秒把未存檔的內容備份到設定資料夾，存檔或關閉分頁後刪掉備份；啟動時若有上次留下的
/// 備份，詢問是否還原。還原的內容放進編輯器但不存檔。
/// Crash recovery for one main window: unsaved text is backed up into the configuration folder a few seconds after an
/// edit, and the backup goes away once the file is saved or its tab closed. At start-up, backups left behind are offered
/// for restoring. Restored text goes into the editor unsaved.
class RecoveryController final : public QObject {
    Q_OBJECT

public:
    using OpenFile = std::function<CodeEditor*(const QString& path)>;

    RecoveryController(QWidget* window, OpenFile open);

    void attach(CodeEditor* editor);
    /// 找上次當掉留下的備份與報告；讀檔在背景 / Look for what an earlier crash left behind; files are read on a worker.
    void offerRecovery();
    void setBackupDelay(int milliseconds);

    static QString backupFolder();
    static QString reportFolder();

private:
    void changed(CodeEditor* editor);
    void forget(CodeEditor* editor);
    void backUp();
    void ask(const QList<RecoveredDocument>& documents);
    void restore(const QList<RecoveredDocument>& documents);
    void apply(CodeEditor* editor, const RecoveredDocument& document);
    void announceReport();

    QWidget* window_;
    OpenFile open_;
    RecoverySession session_;
    QTimer* timer_;
    QSet<CodeEditor*> pending_;
    /// 有備份的編輯器與備份時的路徑 / Editors with a backup, and the path it was made under.
    QHash<CodeEditor*, QString> stored_;
};

}  // namespace je
