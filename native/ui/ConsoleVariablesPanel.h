#pragma once

#include "core/ConsoleVariables.h"

#include <QHash>
#include <QSet>
#include <QWidget>

#include <functional>

class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// Python Console 旁的變數窗格（PyCharm 的 Show Variables）：全域變數的樹，列展開時才向主控台要子項。
/// The variables pane beside the Python Console (PyCharm's Show Variables): a tree of the globals whose
/// children are fetched from the console only when a row is expanded.
class ConsoleVariablesPanel : public QWidget {
    Q_OBJECT

public:
    /// 送出展開要求並回傳它的編號；回覆由 showChildren 交回。
    /// Sends an expansion request and returns its id; the answer comes back through showChildren.
    using Requester = std::function<qint64(const ConsoleVariablePath&)>;

    explicit ConsoleVariablesPanel(QWidget* parent = nullptr);

    void setRequester(Requester requester);
    /// 換成新的摘要；展開過的列會再展開並重新要子項 / Show a new snapshot; rows that were expanded expand again
    /// and fetch their children anew.
    void showSnapshot(const ConsoleSnapshot& snapshot);
    /// 填入展開的結果；在它之後才到的摘要會讓舊回覆作廢 / Fill in an expansion; a snapshot that arrived after the
    /// request makes the answer stale.
    void showChildren(const ConsoleChildren& children);
    void clear();
    QTreeWidget* tree() const { return tree_; }

private:
    QTreeWidgetItem* addRow(QTreeWidgetItem* parent, const ConsoleVariable& variable, int index);
    void addNote(QTreeWidgetItem* parent, const QString& text);
    void onExpanded(QTreeWidgetItem* item);
    void expandRemembered(const QList<QTreeWidgetItem*>& rows);
    QTreeWidgetItem* findItem(const ConsoleVariablePath& path) const;
    static ConsoleVariablePath pathOf(const QTreeWidgetItem* item);
    static QString pathKey(const ConsoleVariablePath& path);

    QTreeWidget* tree_;
    Requester requester_;
    /// 要求編號 → 送出時的摘要世代 / Request id to the snapshot generation it was sent in.
    QHash<qint64, quint64> pending_;
    /// 使用者展開的列，換摘要後照樣展開 / Rows the user expanded, expanded again after a new snapshot.
    QSet<QString> expanded_;
    quint64 generation_ = 0;
};

}  // namespace je
