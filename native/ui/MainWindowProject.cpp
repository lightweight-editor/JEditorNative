// MainWindow 的專案、工作階段、多視窗與鍵盤配置部分。
// The project, session, multi-window and keymap part of MainWindow.

#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/NavigationActions.h"
#include "ui/EditingTools.h"
#include "ui/MarkdownPane.h"
#include "ui/ProjectView.h"
#include "ui/QuickOpenDialog.h"
#include "ui/SettingsDialog.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>

namespace je {

namespace {

constexpr int kNewWindowOffset = 32;
constexpr int kStatusMessageMs = 5000;
constexpr char kEditorStatesKey[] = "editorStates";
// 釘選的分頁跟著專案存，像 PyCharm / Pinned tabs are saved with the project, as in PyCharm.
constexpr char kPinnedFilesKey[] = "pinnedFiles";

QString settingsKey(const QString& root, const char* key) {
    return projectGroup(root) + u'/' + QLatin1StringView(key);
}

// 把一個選單和它所有子選單的動作攤平 / Flatten the actions of a menu and all its submenus.
void collectActions(const QList<QAction*>& actions, QList<QAction*>& result) {
    for (QAction* action : actions) {
        if (QMenu* menu = action->menu()) {
            collectActions(menu->actions(), result);
        } else if (!action->isSeparator() && !action->text().isEmpty()) {
            result.append(action);
        }
    }
}

}  // namespace

void MainWindow::saveProjectSession() {
    if (projectRoot_.isEmpty()) {
        return;
    }
    QStringList open;
    for (CodeEditor* editor : editors()) {
        if (!editor->filePath().isEmpty()) {
            open.append(editor->filePath());
        }
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(settingsKey(projectRoot_, settings_keys::kProjectRoot), projectRoot_);
    settings->setValue(settingsKey(projectRoot_, settings_keys::kProjectOpenFiles), open);
    settings->setValue(settingsKey(projectRoot_, settings_keys::kProjectCurrentFile),
                       currentEditor() != nullptr ? currentEditor()->filePath() : QString());
    // 每個檔案的游標、捲動與摺疊，以 JSON 存，設定檔才看得懂 / Each file's caret, scroll and folds, as readable JSON.
    QJsonObject states;
    for (CodeEditor* editor : editors()) {
        if (!editor->filePath().isEmpty()) {
            states.insert(editor->filePath(), QJsonObject::fromVariantMap(EditingTools::editorState(editor)));
        }
    }
    settings->setValue(settingsKey(projectRoot_, kEditorStatesKey), QJsonDocument(states).toJson(QJsonDocument::Compact));
    settings->setValue(settingsKey(projectRoot_, kPinnedFilesKey), pinnedTabPaths());
    editing_->saveProjectState();
    saveInterruptedAgents(*settings);
    saveSplitSession(*settings, projectGroup(projectRoot_));
}

void MainWindow::restoreProjectSession() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QStringList open = settings->value(settingsKey(projectRoot_, settings_keys::kProjectOpenFiles)).toStringList();
    const QString current = settings->value(settingsKey(projectRoot_, settings_keys::kProjectCurrentFile)).toString();
    const QJsonObject states =
        QJsonDocument::fromJson(settings->value(settingsKey(projectRoot_, kEditorStatesKey)).toByteArray()).object();
    const QStringList pinned = settings->value(settingsKey(projectRoot_, kPinnedFilesKey)).toStringList();
    navigating_ = true;
    for (const QString& path : open) {
        if (!QFileInfo(path).isFile()) {
            continue;
        }
        if (CodeEditor* editor = openFile(path)) {
            EditingTools::restoreEditorState(editor, states.value(path).toObject().toVariantMap());
            // 一開就釘上，後面的檔案超過分頁上限時才不會擠掉它 / Pinned as soon as it opens, so later files past the
            // tab limit cannot evict it.
            if (pinned.contains(path)) {
                setPinned(editor, true);
            }
        }
    }
    if (CodeEditor* editor = current.isEmpty() ? nullptr : editorForPath(current)) {
        tabs_->setCurrentWidget(MarkdownPane::pageFor(editor));
    }
    restoreSplitSession(*settings, projectGroup(projectRoot_));
    navigating_ = false;
}

void MainWindow::populateRecentProjects(QMenu* menu) {
    menu->clear();
    const std::unique_ptr<QSettings> settings = openSettings();
    for (const QString& root : settings->value(settings_keys::kRecentProjects).toStringList()) {
        if (!QFileInfo(root).isDir()) {
            continue;
        }
        const QString text = QStringLiteral("%1\t%2").arg(QFileInfo(root).fileName(), QDir::toNativeSeparators(root));
        menu->addAction(text, this, [this, root] { requestOpenProject(root); });
    }
    menu->addSeparator();
    menu->addAction(tr("Clear Recent Projects"), this,
                    [] { openSettings()->remove(QLatin1StringView(settings_keys::kRecentProjects)); });
}

void MainWindow::recentProjectsPopup() {
    auto* dialog = new QuickOpenDialog(this, tr("Recent projects"));
    QList<QuickItem> items;
    const std::unique_ptr<QSettings> settings = openSettings();
    for (const QString& root : settings->value(settings_keys::kRecentProjects).toStringList()) {
        if (QFileInfo(root).isDir() && pathKey(root) != pathKey(projectRoot_)) {
            items.append({QFileInfo(root).fileName(), QDir::toNativeSeparators(root), root});
        }
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) { requestOpenProject(value.toString()); });
    dialog->popup();
}

void MainWindow::requestOpenProject(const QString& root) {
    if (pathKey(root) == pathKey(projectRoot_)) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    QString mode = settings->value(settings_keys::kOpenProjectMode, QLatin1StringView(kOpenModeAsk)).toString();
    if (mode == QLatin1StringView(kOpenModeAsk) && !projectRoot_.isEmpty()) {
        // 像 PyCharm 一樣問要在哪個視窗開，可以記住選擇
        // Ask which window to use, as PyCharm does; the choice can be remembered.
        QMessageBox box(QMessageBox::Question, tr("Open Project"),
                        tr("Open %1 in this window or in a new window?").arg(QFileInfo(root).fileName()),
                        QMessageBox::Cancel, this);
        QPushButton* thisWindow = box.addButton(tr("This Window"), QMessageBox::AcceptRole);
        QPushButton* newWindow = box.addButton(tr("New Window"), QMessageBox::AcceptRole);
        box.setDefaultButton(newWindow);
        auto* remember = new QCheckBox(tr("Remember, don't ask again"), &box);
        box.setCheckBox(remember);
        box.exec();
        if (box.clickedButton() != thisWindow && box.clickedButton() != newWindow) {
            return;
        }
        mode = QLatin1StringView(box.clickedButton() == newWindow ? kOpenModeNewWindow : kOpenModeThisWindow);
        if (remember->isChecked()) {
            settings->setValue(settings_keys::kOpenProjectMode, mode);
        }
    }
    if (mode != QLatin1StringView(kOpenModeNewWindow) || projectRoot_.isEmpty()) {
        openProject(root);
        return;
    }
    openProjectWindow(root);
}

MainWindow* MainWindow::findProjectWindow(const QString& root) {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (auto* window = qobject_cast<MainWindow*>(widget); window != nullptr && pathKey(window->projectRoot_) == pathKey(root)) {
            return window;
        }
    }
    return nullptr;
}

MainWindow* MainWindow::projectWindow(const QString& root) {
    MainWindow* window = findProjectWindow(root);
    if (window == nullptr) {
        return openProjectWindow(root);
    }
    window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    window->show();
    window->raise();
    window->activateWindow();
    return window;
}

MainWindow* MainWindow::openProjectWindow(const QString& root) {
    // 同一個行程開新視窗：Qt 與共用的資料只載入一次，比另開一個程式省記憶體
    // A new window in the same process: Qt and shared data load once, cheaper than a second program.
    rememberAgentPanel();
    auto* window = new MainWindow;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->restoreState(saveState());
    window->resize(size());
    window->move(pos() + QPoint(scaled(kNewWindowOffset), scaled(kNewWindowOffset)));
    window->openProject(root);
    window->show();
    return window;
}

void MainWindow::setProjectLayout(const ProjectLayout& project) {
    if (project == fileIndex_->layout() || pathKey(project.root()) != pathKey(projectRoot_)) {
        return;
    }
    project.save();
    fileIndex_->setLayout(project);
}

void MainWindow::refreshAfterMove(const QString& from, const QString& to) {
    auto layout = fileIndex_->layout();
    if (layout.relocate(from, to)) {
        setProjectLayout(layout);
    } else {
        fileIndex_->refresh();
    }
}

void MainWindow::onPathRenamed(const QString& oldPath, const QString& newPath) {
    navigation_->onPathRenamed(oldPath, newPath);
    const QString oldKey = pathKey(oldPath);
    for (CodeEditor* editor : editors()) {
        const QString key = pathKey(editor->filePath());
        if (key != oldKey && !key.startsWith(oldKey + u'/')) {
            continue;
        }
        fileWatcher_->removePath(editor->filePath());
        editor->setFilePath(newPath + editor->filePath().mid(oldPath.size()));
        fileWatcher_->addPath(editor->filePath());
        updateTabTitle(editor);
    }
    history_.renamePath(oldPath, newPath);
    recentFiles_.removeIf([&oldKey](const QString& path) { return pathKey(path) == oldKey; });
    refreshAfterMove(oldPath, newPath);
}

void MainWindow::onPathDeleted(const QString& path) {
    const QString deletedKey = pathKey(path);
    QList<CodeEditor*> gone;
    for (CodeEditor* editor : editors()) {
        const QString key = pathKey(editor->filePath());
        // 有未存修改的分頁留著，讓使用者還能另存 / Tabs with unsaved changes stay, so they can still be saved.
        if ((key == deletedKey || key.startsWith(deletedKey + u'/')) && !editor->document()->isModified()) {
            gone.append(editor);
        }
    }
    closeTabs(gone);
    history_.renamePath(path, QString());
    refreshAfterMove(path, {});
    statusBar()->showMessage(tr("Moved %1 to the Recycle Bin").arg(QFileInfo(path).fileName()), kStatusMessageMs);
}

void MainWindow::applyKeymap() {
    // 使用者可在設定檔以 keymap/<動作名稱>=<快捷鍵> 覆寫，例如 keymap/DeleteLine=Ctrl+Y；空字串表示不綁
    // Users override shortcuts with keymap/<action name>=<keys> in the settings, e.g.
    // keymap/DeleteLine=Ctrl+Y; an empty value unbinds the action.
    QList<QAction*> actions;
    collectActions(menuBar()->actions(), actions);
    const std::unique_ptr<QSettings> settings = openSettings();
    QList<QKeySequence> reserved;
    for (QAction* action : actions) {
        // 第一次記下程式內建的快捷鍵，之後每次都從預設重新套用覆寫
        // Remember the built-in shortcuts the first time, then reapply overrides on top of them each time.
        if (!action->property(kDefaultShortcutsProperty).isValid()) {
            action->setProperty(kDefaultShortcutsProperty, QVariant::fromValue(action->shortcuts()));
        }
        const QString key = QLatin1StringView(settings_keys::kKeymapPrefix) + actionKeymapName(action);
        action->setShortcuts(settings->contains(key)
                                 ? QKeySequence::listFromString(settings->value(key).toString(), QKeySequence::PortableText)
                                 : action->property(kDefaultShortcutsProperty).value<QList<QKeySequence>>());
        for (const QKeySequence& shortcut : action->shortcuts()) {
            reserved.append(shortcut);
        }
    }
    CodeEditor::setReservedShortcuts(reserved);
}

}  // namespace je
