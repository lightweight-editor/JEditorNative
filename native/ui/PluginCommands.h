#pragma once

#include "core/PluginCommands.h"
#include "core/RunConfig.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QProcessEnvironment>
#include <QSet>

#include <atomic>

#include <functional>
#include <memory>

class QAction;
class QMainWindow;
class QMenu;

namespace je {

class CodeEditor;
struct PluginInfo;
class PluginResources;
struct PluginResult;

/// 外掛清單變了（市集安裝、移除或停用之後）的通知 / Announces that the plugins changed (after a marketplace install, removal or toggle).
class PluginEvents : public QObject {
    Q_OBJECT

public:
    static PluginEvents& instance();

signals:
    void pluginsChanged(bool languagesChanged);
};

/// 把外掛的指令放進選單並執行它們；也負責外掛的排版程式與新檔範本。
/// 指令一律以參數清單啟動、變數在拆好參數後才代入，從不經過殼層（批次檔例外見 planLaunch）。
/// Puts plugin commands into the menus and runs them; also handles plugin formatters and file
/// templates. Commands always start from argument lists with variables substituted after splitting,
/// never through a shell (batch files: see planLaunch).
class PluginCommandManager : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<CodeEditor*()> currentEditor;
        std::function<QString()> projectRoot;
        std::function<QString()> python;
        std::function<QString()> discoveredPython;
        std::function<void(const QString& title, const RunCommand& command)> runInPanel;
        std::function<void(const QStringList& command, const QString& directory, const QProcessEnvironment& environment,
                           const QString& title)>
            runInTerminal;
        std::function<void(const QString& text)> log;
        std::function<void(const QString& text)> status;
        std::function<void(const QString& path, int caret)> openFileAt;
        /// 在編輯器右鍵選單加入主視窗的動作（PyCharm 的 Go To、Refactor…）/ Adds the main window's actions to the
        /// editor's context menu (PyCharm's Go To, Refactor…).
        std::function<void(QMenu* menu, CodeEditor* editor)> extendEditorMenu;
    };

    PluginCommandManager(QMainWindow* window, Hooks hooks);
    ~PluginCommandManager() override;

    /// 依目前的外掛重建所有動作；預設快捷鍵只在還沒被佔用時套用。
    /// Rebuild every action from the current plugins; a default shortcut applies only when it is free.
    void rebuild();
    void refreshProjectMarkers();
    QList<QAction*> actions() const { return actions_; }

    /// 編輯器的右鍵選單加上 Editor 位置的指令 / Add Editor-placed commands to an editor's context menu.
    void attachEditor(CodeEditor* editor);
    /// 專案樹右鍵選單：New 底下加範本，另外加 ProjectView 位置的指令 / The project tree menu: templates under New and ProjectView commands.
    void extendProjectMenu(QMenu* menu, const QString& path);

    /// 用外掛的排版程式排版；pluginId 為空表示任何適用的。有開始執行時回傳 true。
    /// Format with a plugin formatter; an empty pluginId means any that applies. True when one started.
    bool formatWithPlugin(CodeEditor* editor, const QString& pluginId, std::function<void()> whenUnavailable = {});
    /// 這個語言目前適用的外掛排版程式（給設定頁列選項）/ The plugin formatters that apply to a language now.
    QList<PluginFormatter> formattersFor(const QString& languageId) const;

private:
    QAction* createAction(const PluginCommand& command, const PluginInfo& plugin);
    QMenu* hostMenu(const QString& placement, const PluginInfo& plugin);
    QMenu* subMenu(QMenu* parent, const QString& title);
    void updateVisibility();
    void showAllActions();
    CommandContext contextFor(CodeEditor* editor, const QString& pathOverride = {}) const;
    bool appliesHere(const CommandWhen& when, const CommandContext& context) const;
    void run(const PluginCommand& command, const QString& pathOverride);
    bool askInputs(const PluginCommand& command, CommandContext& context);
    void dispatch(CodeEditor* editor, const QList<PluginCommand>& commands, CommandContext context,
                  std::function<void()> whenUnavailable = {});
    bool report(const PluginResult& result);
    void createFromTemplate(const PluginFileTemplate& entry, const QString& selectedPath);

    QMainWindow* window_;
    Hooks hooks_;
    QList<QAction*> actions_;
    QList<QMenu*> createdMenus_;
    QHash<QAction*, PluginCommand> commands_;
    std::shared_ptr<PluginResources> resources_;
    std::shared_ptr<std::atomic_bool> markersToken_;
    QSet<QString> markers_;
};

}  // namespace je
