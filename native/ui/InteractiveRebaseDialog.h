#pragma once

#include "core/GitRebase.h"

#include <QDialog>
#include <QHash>
#include <QList>

class QLabel;
class QPlainTextEdit;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// PyCharm 的互動式變基視窗：每列一個提交（舊的在上，和 git 的待辦清單同序），可選動作、拖曳或 Alt+↑／↓
/// 重新排序，reword 與 squash 的訊息直接在下方編輯。按下開始後以 startRequested 交出計畫。
/// PyCharm's interactive rebase window: one commit per row (oldest at the top, in the order of git's todo), with an
/// action each, reordering by drag or Alt+Up/Down, and the reword and squash messages edited below. Start hands the
/// plan over through startRequested.
class InteractiveRebaseDialog : public QDialog {
    Q_OBJECT

public:
    /// original 是讀到的提交；arranged 是預先排好的安排（例如 Squash Commits… 選的提交）。
    /// original is the commits as read; arranged is a preset arrangement (the commits chosen for Squash Commits…, say).
    InteractiveRebaseDialog(QWidget* parent, const QList<RebaseEntry>& original, const QList<RebaseEntry>& arranged);

    QList<RebaseEntry> plan() const;
    /// 選取的列都改成這個動作 / Give the selected rows this action.
    void setSelectedAction(RebaseAction action);
    /// 選取的列上移（-1）或下移（1）一列 / Move the selected rows up (-1) or down (1) by one.
    void moveSelection(int direction);
    /// 選取某個提交那一列並顯示它的訊息 / Select a commit's row and show its message.
    void selectCommit(const QString& hash);

    /// 動作的顯示名稱 / The display name of an action.
    static QString actionText(RebaseAction action);

signals:
    void startRequested(const QList<RebaseEntry>& chosen);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void setupList(const QList<RebaseEntry>& arranged);
    QWidget* buildSplitter();
    QWidget* buildToolbar();
    void addRow(const RebaseEntry& entry);
    void refreshRows();
    void showMessage();
    void storeMessage();
    void start();
    RebaseAction actionOf(const QTreeWidgetItem* item) const;

    QTreeWidget* list_;
    QLabel* messageLabel_;
    QPlainTextEdit* message_;
    QTimer* refreshTimer_;
    QList<RebaseEntry> original_;
    QHash<QString, RebaseEntry> entries_;
    /// 訊息框正在編輯哪個提交的訊息；唯讀時為空 / Whose message the editor edits; empty while read-only.
    QString messageTarget_;
    bool updating_ = false;
};

}  // namespace je
