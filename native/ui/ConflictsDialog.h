#pragma once

#include "core/MergeConflicts.h"

#include <QDialog>

#include <functional>

class QPushButton;
class QTreeWidget;

namespace je {

class GitRepository;

/// 存檔後才繼續的寫入（和 GitRepository::prepareWrite 相同）/ Save first, then continue (as GitRepository::prepareWrite).
using ConflictSaveAll = std::function<bool(std::function<void()>)>;

/// 在寫入通道上以一邊解決這些檔案的衝突，完成後回報並重新讀取狀態；done 在 context 還在時才呼叫。
/// 需要先等存檔時回傳 false，存完後自動重試。
/// Resolve these files with one side on the write lane, then report and re-read the status; done is
/// called only while context is alive. Returns false when it first waits for a save and retries after it.
bool resolveConflictFiles(GitRepository* repository, QObject* context, const ConflictSaveAll& saveAll,
                          const QStringList& paths, ConflictSide side, std::function<void(const QString& error)> done = {});

/// PyCharm 的 Conflicts 對話框：列出衝突檔案，選一邊接受或開啟三方合併。
/// PyCharm's Conflicts dialog: lists the conflicted files to accept one side or open the three-way merge.
class ConflictsDialog : public QDialog {
    Q_OBJECT

public:
    ConflictsDialog(QWidget* parent, GitRepository* repository, ConflictSaveAll saveAll);

    /// 開啟對話框，已開啟時帶到前面 / Open the dialog, or bring the open one forward.
    static ConflictsDialog* showFor(QWidget* window, GitRepository* repository, const ConflictSaveAll& saveAll);
    /// 開啟一個檔案的三方合併；只能選一邊的檔案改開清單 / Open one file's merge; a file that can only take a side opens the list.
    /// @return 改開清單時的對話框 / The dialog when the list was opened instead.
    static ConflictsDialog* resolveFile(QWidget* window, GitRepository* repository, const ConflictSaveAll& saveAll,
                            const QString& relativePath);

signals:
    /// 把還沒解決的衝突交給代理 / Hand the unresolved conflicts to an agent.
    void sendRequested(const QString& text);

private:
    void refresh();
    void sendToAgent();
    void acceptSide(ConflictSide side);
    void mergeCurrent();
    void updateButtons();
    QStringList selectedPaths() const;

    GitRepository* repository_;
    ConflictSaveAll saveAll_;
    QTreeWidget* files_;
    QPushButton* yours_;
    QPushButton* theirs_;
    QPushButton* merge_;
    QPushButton* send_;
    bool busy_ = false;
    bool sawConflicts_ = false;
};

}  // namespace je
