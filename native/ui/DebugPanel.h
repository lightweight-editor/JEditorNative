#pragma once

#include "ui/DebugSession.h"

#include <QSet>
#include <QWidget>

class QAction;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// 除錯面板：工具列、呼叫堆疊、變數樹（展開時才向轉接器要資料）與主控台（輸出與求值）。
/// The debug panel: toolbar, call stack, a variables tree that asks the adapter only when a node is
/// expanded, and a console with the program's output and an evaluation prompt.
class DebugPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxConsoleLines = 20000;

    explicit DebugPanel(DebugSession* session, QWidget* parent = nullptr);

    /// 工具列按鈕用 MainWindow 的動作，快捷鍵與啟用狀態只管一處。
    /// Toolbar buttons use MainWindow's actions, so shortcuts and enabled state live in one place.
    void addToolbarAction(QAction* action);
    /// 切到主控台並放入一個運算式（Alt+F8）/ Switch to the console with an expression in the prompt (Alt+F8).
    void focusConsole(const QString& expression);
    void clearConsole();

signals:
    void locationActivated(const QString& path, int line, int column);

private:
    QWidget* createDebuggerTab();
    QWidget* createConsoleTab();
    QWidget* createWatchesTab();
    void refreshWatches();
    void setupKeys();
    void addWatch(const QString& expression);
    void showVariableMenu(const QPoint& position);
    void setVariableValue(QTreeWidgetItem* item);
    void onStateChanged(DebugSession::State state);
    void onThreadsChanged();
    void onFramesChanged();
    void onScopesChanged(const QList<DebugVariable>& scopes);
    void onItemExpanded(QTreeWidgetItem* item);
    void addVariables(QTreeWidgetItem* parent, const QList<DebugVariable>& variables);
    QTreeWidgetItem* createVariableItem(const DebugVariable& variable) const;
    QString itemPath(const QTreeWidgetItem* item) const;
    void appendConsole(const QString& text, bool error);
    void evaluatePrompt();

    DebugSession* session_;
    QHBoxLayout* toolbar_;
    QLabel* status_;
    QTabWidget* tabs_;
    QComboBox* threads_;
    QListWidget* frames_;
    QTreeWidget* variables_;
    QPlainTextEdit* console_;
    QLineEdit* prompt_;
    QTreeWidget* watches_ = nullptr;
    QLineEdit* watchInput_ = nullptr;
    // 每次換框架就換一代，舊的變數回應不會填進新的樹
    // A new generation per frame change, so a late answer never fills the new tree.
    int generation_ = 0;
    // 使用者展開過的節點（名稱路徑），逐步執行之後自動再展開，就像 PyCharm
    // Nodes the user expanded, by name path, re-expanded after each step as PyCharm does.
    QSet<QString> expandedPaths_;
};

}  // namespace je
