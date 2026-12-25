#pragma once

#include "core/OwnEdits.h"
#include "core/ReplaceInFiles.h"

#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>
#include <memory>

namespace je {

class CodeEditor;

struct ReplaceTarget {
    QString path;
    QByteArray diskVersion;
    QPointer<CodeEditor> editor;
    int revision = -1;
    QList<LspTextEdit> edits;

    bool disk() const { return !diskVersion.isEmpty() || (!edits.isEmpty() && revision < 0); }
};

/// 一次只準備一個檔案，限制尖峰記憶體。主執行緒只比對編輯器身分並套用可復原的修改。
/// Keep one file in flight to bound peak memory. The UI verifies editor identity and applies undoable edits.
class ReplaceJob final : public QObject {
    Q_OBJECT

public:
    using Lookup = std::function<CodeEditor*(const QString&)>;
    explicit ReplaceJob(QObject* parent = nullptr);
    ~ReplaceJob() override;

    void start(QList<ReplaceTarget> targets, ReplacementSpec spec, Lookup lookup);
    void startWorkspace(const WorkspaceEdits& edits, const QList<CodeEditor*>& open, Lookup lookup);
    void cancel();
    void openingFile(const QString& path);
    void checkOpenFiles();

signals:
    /// 寫進沒有開啟的檔案；開著的只改編輯器，由使用者存檔 / Written to a file that is not open. Open ones only change in the editor and are saved by the user.
    void written(const QString& path, const QList<je::SavedText>& saves);
    void finished(int replaced, const QStringList& skipped, bool cancelled);

private:
    void begin(const QString& title);
    void prepareNext();
    bool isCurrent(const ReplaceTarget& target) const;
    void apply(const PreparedReplacement& result);
    void advance(int count);

    QList<ReplaceTarget> targets_;
    ReplacementSpec spec_;
    Lookup lookup_;
    int current_ = 0;
    int replaced_ = 0;
    QStringList skipped_;
    QSet<QString> opening_;
    quint64 id_ = 0;
    std::shared_ptr<std::atomic_bool> cancel_ = std::make_shared<std::atomic_bool>(false);
    std::shared_ptr<std::atomic_bool> opened_;
};

}  // namespace je
