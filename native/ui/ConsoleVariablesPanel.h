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
    /// 送出設值要求並回傳它的編號；失敗的回覆也由 showChildren 交回。
    /// Sends a set request and returns its id; a failure comes back through showChildren as well.
    using Setter = std::function<qint64(const ConsoleVariablePath&, const QString&)>;

    explicit ConsoleVariablesPanel(QWidget* parent = nullptr);

    void setRequester(Requester requester);
    void setSetter(Setter setter);
    /// 這一列能不能設值：頂層名稱，或 list、dict 的一項 / Whether a row can be set: a top-level name, or an item
    /// of a list or dict.
    static bool canSetValue(const QTreeWidgetItem* item);
    /// 把字面值送去設給這一列；送不出去時回傳 false / Send a literal to be set on a row; false when it cannot go.
    bool setValue(const QTreeWidgetItem* item, const QString& literal);
    /// 換成新的摘要；展開過的列會再展開並重新要子項 / Show a new snapshot; rows that were expanded expand again
    /// and fetch their children anew.
    void showSnapshot(const ConsoleSnapshot& snapshot);
    /// 填入展開的結果；在它之後才到的摘要會讓舊回覆作廢 / Fill in an expansion; a snapshot that arrived after the
    /// request makes the answer stale.
    void showChildren(const ConsoleChildren& children);
    void clear();
    QTreeWidget* tree() const { return tree_; }

signals:
    /// 使用者要用資料檢視看這個變數（右鍵選單或雙擊表格型別）/ The user asked to open this variable in the Data
    /// View (from the context menu, or by double-clicking a tabular type).
    void viewDataRequested(const je::ConsoleVariablePath& path, const QString& title);
    /// 主控台拒絕了設值（不是字面值、找不到變數等）/ The console refused a set (not a literal, gone, and so on).
    void valueRejected(const QString& error);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void showMenu(const QPoint& position);
    void askValue(const ConsoleVariablePath& path);
    /// 能用資料檢視開啟時的動作文字，否則是空字串 / The Data View action text, empty when the row cannot open there.
    static QString dataViewText(const QTreeWidgetItem* item);
    static QString titleOf(const QTreeWidgetItem* item);
    QTreeWidgetItem* addRow(QTreeWidgetItem* parent, const ConsoleVariable& variable, int index);
    void addNote(QTreeWidgetItem* parent, const QString& text);
    void onExpanded(QTreeWidgetItem* item);
    void expandRemembered(const QList<QTreeWidgetItem*>& rows);
    QTreeWidgetItem* findItem(const ConsoleVariablePath& path) const;
    static ConsoleVariablePath pathOf(const QTreeWidgetItem* item);
    static QString pathKey(const ConsoleVariablePath& path);

    QTreeWidget* tree_;
    Requester requester_;
    Setter setter_;
    /// 還沒回覆的設值要求 / Set requests not answered yet.
    QSet<qint64> pendingSets_;
    /// 要求編號 → 送出時的摘要世代 / Request id to the snapshot generation it was sent in.
    QHash<qint64, quint64> pending_;
    /// 使用者展開的列，換摘要後照樣展開 / Rows the user expanded, expanded again after a new snapshot.
    QSet<QString> expanded_;
    quint64 generation_ = 0;
};

}  // namespace je
