#pragma once

#include "core/LspTypes.h"
#include "core/NavigationHistory.h"
#include "core/RecentLocations.h"
#include "ui/QuickOpenDialog.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

class QAction;
class QDockWidget;
class QMainWindow;
class QMenu;
class QTimer;

namespace je {

class BreakpointStore;
class CodeEditor;
class EditorLsp;
class FileIndex;
class HierarchyPanel;
class BookmarksPanel;
class QuickOpenDialog;
class SymbolIndex;
struct PythonRelations;
struct RelationRequest;

/// PyCharm 預設鍵盤配置裡其餘的導覽與編輯動作：Go to Class／Symbol／Implementation／Test、呼叫與型別階層、
/// 錯誤跳轉、最近位置、Switcher、Search Everywhere、使用處、括號與區塊移動、敘述與元素搬移、摺疊進階、
/// 編號書籤等。主視窗只透過 Hooks 提供它需要的東西。
/// The rest of PyCharm's default-keymap navigation and editor actions: Go to Class / Symbol /
/// Implementation / Test, call and type hierarchies, error stepping, recent locations, the
/// Switcher, Search Everywhere, usages, bracket and block movement, statement and element moves,
/// folding extras, numbered bookmarks and more. The main window hands over what it needs via Hooks.
class NavigationActions : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<CodeEditor*()> currentEditor;
        std::function<QList<CodeEditor*>()> editors;
        std::function<EditorLsp*(CodeEditor*)> lspFor;
        std::function<CodeEditor*(const QString&)> openFile;
        std::function<CodeEditor*(const QString&)> openInSplit;
        std::function<void(const QString&, const LspPosition&)> openLocation;
        std::function<QString()> projectRoot;
        std::function<FileIndex*()> fileIndex;
        std::function<QStringList()> recentFiles;
        std::function<QList<QAction*>()> menuActions;
        std::function<void(QWidget*)> showPanel;
        std::function<void(const QString&)> selectInProject;
        std::function<void(const QString&)> openTerminalAt;
        std::function<void()> showCommitPanel;
        std::function<void(CodeEditor*)> closeEditor;
        std::function<void()> recordPlace;
        std::function<BreakpointStore*()> bookmarks;
        /// 檔案以外可以去的地方，例如代理與工作樹；data 是 std::function<void()> / Places other than files, such as agents and worktrees. Their
        /// data is a std::function<void()>.
        std::function<QList<QuickItem>()> places;
        /// 重新找，找到更多時呼叫 / Looks again and calls back when there is more.
        std::function<void(QObject*, const std::function<void()>&)> findPlaces;
    };

    NavigationActions(QMainWindow* window, Hooks hooks);
    ~NavigationActions() override;

    void addNavigateMenuActions(QMenu* navigate);
    void addEditMenuActions(QMenu* edit);
    void addCodeMenuActions(QMenu* code);
    void addViewMenuActions(QMenu* view);
    void attachEditor(CodeEditor* editor);
    void setProjectRoot(const QString& root);
    void onPathRenamed(const QString& oldPath, const QString& newPath);
    /// 換掉 Select In（Alt+F1）原本直接選取的動作 / Replaces the old direct Select Opened File action.
    void selectIn();

    /// Search Everywhere：標題列的搜尋鈕也用它 / Search Everywhere, which the header's search button uses too.
    void searchEverywhere();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QAction* add(QMenu* menu, const QString& text, const QKeySequence& shortcut, const std::function<void()>& slot);
    std::function<void()> onEditor(const std::function<void(CodeEditor*)>& action);
    EditorLsp* currentLsp() const;
    NavigationPoint placeOf(CodeEditor* editor) const;

    // 導覽（NavigationLsp.cpp）/ Navigation backed by the language server (NavigationLsp.cpp).
    void goToSymbol(bool classesOnly);
    void fillSymbols(QuickOpenDialog* dialog, bool classesOnly, const QString& query);
    void goToLocations(const QString& method, const QString& provider, const QString& missing);
    enum class RelationView { Base, Methods, Related };
    void showRelations(RelationView view);
    void startRelations(RelationView view, RelationRequest request, const QStringList& open,
                        const std::function<bool()>& current);
    void presentRelations(RelationView view, const PythonRelations& relations);
    void goToSuperMethod(const QString& name, const NavigationPoint& base);
    void cancelRelations();
    void goToTest();
    void showHierarchy(bool calls);
    void showUsagesPopup();
    void highlightUsagesInFile(bool sticky);
    void showTypeInfo();
    std::function<bool()> navigationGuard(CodeEditor* editor);
    void showQuickDefinition();
    void showContextInfo();

    // 彈出清單（NavigationPopups.cpp）/ Popups (NavigationPopups.cpp).
    void showRecentLocations(bool editsOnly);
    void goToLastEdit();
    void showSwitcher(bool backward);
    void showTabList();
    void showNavigationBar();
    void showFilePath();
    void switchHeaderSource();
    void fillSearchEverywhere(QuickOpenDialog* dialog);

    // 編輯器動作（NavigationEditing.cpp）/ Editor actions (NavigationEditing.cpp).
    void stepDiagnostic(bool forward);
    void showErrorDescription();
    void stepMethod(int direction);
    void matchBrace();
    void codeBlockEdge(bool end, bool select);
    void autoIndentLines();
    void blockComment();
    void cyclicExpandWord(bool backward);
    void moveStatement(int direction);
    void moveElement(int direction);
    void findWordAtCaret(bool backward);
    void foldSelection();
    void foldRecursively(bool fold);
    void foldToLevel(int level, bool all);
    void refreshBookmarks();
    void saveMnemonics();
    void toggleNumberedBookmark(int number);
    void goToNumberedBookmark(int number);
    void toggleMnemonicBookmark();
    void goToMnemonic();
    void addCaretsToLineEnds();

    QMainWindow* window_;
    Hooks hooks_;
    RecentLocations recent_;
    SymbolIndex* symbols_;
    HierarchyPanel* hierarchy_ = nullptr;
    BookmarksPanel* bookmarksPanel_ = nullptr;
    QDockWidget* bookmarksDock_ = nullptr;
    QHash<QChar, NavigationPoint> mnemonics_;
    QStringList expansionCandidates_;
    int expansionIndex_ = -1;
    int expansionStart_ = -1;
    int expansionEnd_ = -1;
    QPointer<CodeEditor> expansionEditor_;
    QTimer* bookmarkTimer_ = nullptr;
    quint64 definitionRequest_ = 0;
    std::shared_ptr<std::atomic_bool> relationCancel_;
    QTimer* shiftTimer_;
    bool shiftArmed_ = false;
    quint64 shiftReleaseTimestamp_ = 0;
    int usageIndex_ = -1;
};

}  // namespace je
