#pragma once

#include "ui/ConsoleOutput.h"
#include "ui/DebugSession.h"

#include <QPersistentModelIndex>
#include <QPointer>
#include <QSet>
#include <QWidget>

class QAction;
class QComboBox;
class QFutureWatcherBase;
class QInputDialog;
class QMenu;
class QToolBar;
class QLabel;
class QLineEdit;
class QListWidget;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class FileIndex;
struct ProjectSymbol;

/// 除錯面板：工具列、呼叫堆疊、變數樹（展開時才向轉接器要資料）與主控台（輸出與求值）。
/// The debug panel: toolbar, call stack, a variables tree that asks the adapter only when a node is
/// expanded, and a console with the program's output and an evaluation prompt.
class DebugPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxConsoleLines = ConsoleOutput::kHistoryLines;

    explicit DebugPanel(DebugSession* session, QWidget* parent = nullptr, FileIndex* files = nullptr);

    /// 工具列按鈕用 MainWindow 的動作，快捷鍵與啟用狀態只管一處。
    /// Toolbar buttons use MainWindow's actions, so shortcuts and enabled state live in one place.
    void addToolbarAction(QAction* action);
    /// 切到主控台並放入一個運算式（Alt+F8）/ Switch to the console with an expression in the prompt (Alt+F8).
    void focusConsole(const QString& expression);
    void clearConsole();
    /// 在主控台顯示別人求值的結果 / Show in the console what someone else evaluated.
    void showEvaluation(const QString& prompt, bool ok, const QString& result);
    /// 放在工具列下面的說明列 / A bar below the toolbar.
    void addBar(QWidget* bar);
    /// 「行內顯示值」（設定選單與 Settings › Run and Terminal 共用一個設定）/ Show Values Inline (one setting
    /// shared by the panel's settings menu and Settings › Run and Terminal).
    bool showValuesInline() const;
    /// 設定對話框改過之後重新讀取 / Read the setting again after the Settings dialog changed it.
    void reloadSettings();
    /// 只讀畫面已有的值，不展開、不求值 / Read displayed values without expanding or evaluating anything.
    QList<DebugVariable> loadedLocals(bool includeExpanded = false) const;

signals:
    void locationActivated(const QString& path, int line, int column);
    void message(const QString& text);
    /// 目前框架的區域變數（第一個範圍）載入完成，行內值就用這份，不另外求值。
    /// The current frame's locals (the first scope) arrived; inline values use them, with no extra evaluation.
    void localsLoaded(const QList<je::DebugVariable>& variables);
    void showValuesInlineChanged(bool on);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    static constexpr int kReferenceRole = Qt::UserRole + 1;
    static constexpr int kProcessRole = Qt::UserRole + 2;
    static constexpr int kTypeColumn = 2;
    QWidget* createDebuggerTab();
    QWidget* createSettingsButton();
    /// 下次開始偵錯才生效的選項 / An option that applies when debugging starts next.
    QAction* addLaunchOption(QMenu* menu, const QString& text, const char* key, const QString& tip);
    QWidget* createConsoleTab();
    QWidget* createWatchesTab();
    void refreshWatch(QTreeWidgetItem* item);
    void addWatch(const QString& expression);
    void newWatch();
    void showWatchMenu(const QPoint& position);
    void showVariableMenu(const QPoint& position);
    /// 在資料檢視裡開啟這個運算式的值（每頁一個 evaluate 請求）/ Open this expression's value in the Data View
    /// (one evaluate request per page).
    void openDataView(const QString& expression, const QString& title);
    void setVariableValue(const QPersistentModelIndex& index);
    void jumpToTypeSource(const QPersistentModelIndex& index);
    void showTypeMatches(const QList<ProjectSymbol>& matches);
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
    QPointer<FileIndex> files_;
    QPointer<QInputDialog> valueEditor_;
    QFutureWatcherBase* typeLookup_ = nullptr;
    QToolBar* toolbar_;
    QLabel* status_;
    QTabWidget* tabs_;
    QComboBox* threads_;
    QListWidget* frames_;
    QTreeWidget* variables_;
    ConsoleOutput* console_;
    QLineEdit* prompt_;
    QTreeWidget* watches_ = nullptr;
    QLineEdit* watchInput_ = nullptr;
    QAction* showValuesInline_ = nullptr;
    QAction* justMyCode_ = nullptr;
    QAction* childProcesses_ = nullptr;
    // 每次換框架就換一代，舊的變數回應不會填進新的樹
    // A new generation per frame change, so a late answer never fills the new tree.
    quint64 generation_ = 0;
    // 使用者展開過的節點（名稱路徑），逐步執行之後自動再展開，就像 PyCharm
    // Nodes the user expanded, by name path, re-expanded after each step as PyCharm does.
    QSet<QString> expandedPaths_;
};

}  // namespace je
