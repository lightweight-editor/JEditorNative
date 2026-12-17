#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

#include <functional>

class QMainWindow;
class QMenu;
class QStatusBar;
class QTimer;
class QToolButton;
class QAction;

namespace je {

class BreakpointStore;
class CodeEditor;
class EditorLsp;
class MacroRecorder;
class SnippetController;
enum class SnippetMode;

/// 原本 JEditor 有、PyCharm 也有的編輯工具：編碼與換行、自動存檔、書籤、文字轉換、
/// 擴大／縮小選取、巨集、即時範本、使用處標示、拖放開檔、自動換行，以及狀態列的格式指示。
/// 主視窗只透過 Hooks 提供它需要的東西，所以 MainWindow 本身幾乎不用改。
/// The editing tools the original JEditor had and PyCharm has too: encodings and line separators,
/// auto-save, bookmarks, text transforms, extend/shrink selection, macros, live templates, usage
/// highlighting, drag-and-drop opening, soft wrap, and the format indicators in the status bar.
/// The main window only hands over what it needs through Hooks, so MainWindow itself barely changes.
class EditingTools : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<CodeEditor*()> currentEditor;
        std::function<QList<CodeEditor*>()> editors;
        std::function<bool(CodeEditor*)> saveEditor;
        std::function<void(const QString&)> openFile;
        std::function<void(const QString&)> openProject;
        std::function<QString()> projectRoot;
    };

    static constexpr char kAutoSaveOnDeactivateKey[] = "editor/autoSaveOnDeactivate";
    static constexpr char kAutoSaveIdleSecondsKey[] = "editor/autoSaveIdleSeconds";

    EditingTools(QMainWindow* window, Hooks hooks);
    ~EditingTools() override;

    void addFileMenuActions(QMenu* file);
    void addEditMenuActions(QMenu* edit);
    void addNavigateMenuActions(QMenu* navigate);
    void addViewMenuActions(QMenu* view);
    void addStatusWidgets(QStatusBar* statusBar);

    void attachEditor(CodeEditor* editor, EditorLsp* lsp);
    void setCurrentEditor(CodeEditor* editor);

    /// 換專案：先存舊專案的書籤，再讀新專案的 / Switch project: save the old project's bookmarks, load the new one's.
    void setProjectRoot(const QString& root);
    void saveProjectState();

    /// 每個檔案的游標、捲動、摺疊，給工作階段存回 / A file's caret, scroll and folds, for the session.
    static QVariantMap editorState(CodeEditor* editor);
    static void restoreEditorState(CodeEditor* editor, const QVariantMap& state);

    /// 設定改了之後重讀自動存檔的設定 / Re-read the auto-save settings after they changed.
    void applySettings();

    BreakpointStore* bookmarks() const { return bookmarks_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void addTextMenu(QMenu* edit);
    void addConversionMenus(QMenu* text);
    void addMacroMenu(QMenu* edit);
    void populateEncodingMenu(QMenu* menu, bool reload);
    void populateLineSeparatorMenu(QMenu* menu);
    void reloadWithEncoding(CodeEditor* editor, const QString& name);
    void insertLiveTemplate(SnippetMode mode);
    void toggleBookmark();
    void jumpToBookmark(int direction);
    void showBookmarks();
    void connectBookmarks(CodeEditor* editor);
    void updateIndicators();
    void autoSave();
    QAction* add(QMenu* menu, const QString& text, const QKeySequence& shortcut, const std::function<void()>& slot);
    std::function<void()> onEditor(const std::function<void(CodeEditor*)>& action);

    QMainWindow* window_;
    Hooks hooks_;
    BreakpointStore* bookmarks_;
    MacroRecorder* macros_;
    QHash<CodeEditor*, SnippetController*> snippets_;
    QPointer<CodeEditor> current_;
    QString projectRoot_;
    QTimer* idleTimer_;
    bool autoSaveOnDeactivate_ = true;
    QToolButton* lineSeparatorButton_ = nullptr;
    QToolButton* encodingButton_ = nullptr;
    QToolButton* languageButton_ = nullptr;
    QToolButton* indentButton_ = nullptr;
    QAction* softWrapAction_ = nullptr;
    QAction* recordAction_ = nullptr;
};

}  // namespace je
