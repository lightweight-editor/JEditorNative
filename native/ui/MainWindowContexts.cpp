// MainWindow 的 Tasks & Contexts：把一組開啟的檔案存成有名字的情境，之後再載入。
// The Tasks & Contexts part of MainWindow: save a set of open files as a named context and load it later.

#include "ui/MainWindow.h"

#include "core/IssueTasks.h"
#include "core/Settings.h"
#include "core/WorkContexts.h"
#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"
#include "ui/GitIntegration.h"
#include "ui/GitWorktreeDialogs.h"
#include "ui/IssueBrowser.h"
#include "ui/MarkdownPane.h"
#include "ui/QuickOpenDialog.h"
#include "ui/TasksPanel.h"
#include "ui/ToolWindows.h"

#include <QApplication>
#include <QLineEdit>
#include <QFileInfo>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr char kContextsKey[] = "contexts";

QString contextsKey(const QString& root) {
    return projectGroup(root) + u'/' + QLatin1StringView(kContextsKey);
}

QList<WorkContext> storedContexts(const QString& root) {
    return readWorkContexts(openSettings()->value(contextsKey(root)).toByteArray());
}

void storeContexts(const QString& root, const QList<WorkContext>& contexts) {
    openSettings()->setValue(contextsKey(root), writeWorkContexts(contexts));
}

QString durationText(qint64 seconds) {
    constexpr qint64 kMinute = 60;
    constexpr qint64 kHour = 60 * kMinute;
    return seconds >= kHour ? MainWindow::tr("%1 h %2 min").arg(seconds / kHour).arg(seconds % kHour / kMinute)
                            : MainWindow::tr("%1 min").arg(seconds / kMinute);
}

// 目前開啟的檔案（含游標、捲動與摺疊）存成情境 / The open files, with caret, scroll and folds, as a context.
WorkContext snapshot(const QString& name, const QList<CodeEditor*>& editors, CodeEditor* current) {
    WorkContext context{name, {}, current ? current->filePath() : QString(), {}, QDateTime::currentDateTimeUtc()};
    for (CodeEditor* editor : editors) {
        if (!editor->filePath().isEmpty() && !context.files.contains(editor->filePath())) {
            context.files.append(editor->filePath());
            context.states.insert(editor->filePath(), QJsonObject::fromVariantMap(EditingTools::editorState(editor)));
        }
    }
    return context;
}

}  // namespace

void MainWindow::addContextActions(QMenu* tools) {
    QMenu* menu = tools->addMenu(tr("Tasks && Contexts"));
    addAction(menu, tr("Save Context…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_S), [this] { saveContext(); });
    addAction(menu, tr("Load Context…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_L), [this] { chooseContext(false); });
    addAction(menu, tr("Clear Context"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_X), [this] {
        applyContext({});
        activateContext({});
    });
    addAction(menu, tr("Delete Context…"), QKeySequence(), [this] { chooseContext(true); });
    menu->addSeparator();
    auto* tasks = addAction(menu, tr("Tasks and Time Tracking"), {}, [this] {
        auto* panel = findChild<TasksPanel*>();
        if (!panel) {
            panel = new TasksPanel(fileIndex_, [this] { return currentPlace(); }, bottomTabs_);
            toolWindows_->addPanel(QStringLiteral("tasks"), panel, tr("Tasks and Time Tracking"));
            connect(panel, &TasksPanel::locationRequested, this,
                    [this](const QString& path, int line, int column) { openLocation(path, {line, column}); });
            auto* timer = new QToolButton(statusBar());
            timer->setAutoRaise(true);
            timer->hide();
            statusBar()->addPermanentWidget(timer);
            connect(panel, &TasksPanel::timerUpdated, timer, [timer](const QString& elapsed, const QString& title) {
                timer->setText(elapsed);
                timer->setToolTip(title.toHtmlEscaped());
                timer->setVisible(!elapsed.isEmpty());
            });
            connect(timer, &QToolButton::clicked, panel, [this, panel] {
                showBottomPanel(panel);
                panel->selectRunningTask();
            });
        }
        showBottomPanel(panel);
    });
    toolWindows_->link(QStringLiteral("tasks"), tasks);
    addAction(menu, tr("Open Task…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_N), [this] { openTask(); });
    addAction(menu, tr("Start Agent on Issue…"), QKeySequence(), [this] { startOnIssue(); });
    addAction(menu, tr("Configure Issue Tracker…"), QKeySequence(), [this] { issues()->configure(); });
    // 只在前景計時：切到別的程式時先記下，回來再開始 / Time counts only in the foreground: flush on leaving, restart on return.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            contextClock_.restart();
        } else {
            flushContextTime();
            contextClock_.invalidate();
        }
    });
}

void MainWindow::flushContextTime() {
    if (activeContext_.isEmpty() || projectRoot_.isEmpty() || !contextClock_.isValid()) {
        return;
    }
    constexpr qint64 kMillisecondsPerSecond = 1000;
    const qint64 seconds = contextClock_.restart() / kMillisecondsPerSecond;
    if (seconds > 0) {
        storeContexts(projectRoot_, withTimeSpent(storedContexts(projectRoot_), activeContext_, seconds));
    }
}

void MainWindow::activateContext(const QString& name) {
    flushContextTime();
    activeContext_ = name;
    contextClock_.restart();
}

void MainWindow::saveContext() {
    if (projectRoot_.isEmpty()) {
        statusBar()->showMessage(tr("Open a project to save a context"), kStatusMs);
        return;
    }
    CodeEditor* current = currentEditor();
    const QString suggestion = current ? QFileInfo(current->filePath()).completeBaseName() : QString();
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Save Context"), tr("Context name:"), QLineEdit::Normal, suggestion, &ok);
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    flushContextTime();
    const WorkContext context = snapshot(name, editors(), current);
    storeContexts(projectRoot_, withContext(storedContexts(projectRoot_), context));
    activateContext(context.name.trimmed());
    const int count = static_cast<int>(std::min<qsizetype>(context.files.size(), kMaxContextFiles));
    statusBar()->showMessage(tr("Saved context %1 with %n file(s)", nullptr, count).arg(name.trimmed()), kStatusMs);
}

void MainWindow::chooseContext(bool remove) {
    const QList<WorkContext> contexts = projectRoot_.isEmpty() ? QList<WorkContext>() : storedContexts(projectRoot_);
    if (contexts.isEmpty()) {
        statusBar()->showMessage(tr("No saved contexts in this project"), kStatusMs);
        return;
    }
    auto* dialog = new QuickOpenDialog(this, remove ? tr("Delete context") : tr("Load context"));
    dialog->setKeepOrder(true);
    QList<QuickItem> items;
    for (const auto& context : contexts) {
        const QString saved = QLocale().toString(context.saved.toLocalTime(), QLocale::ShortFormat);
        QString detail = tr("%n file(s) · %1", nullptr, static_cast<int>(context.files.size())).arg(saved);
        if (context.seconds > 0) {
            detail += QStringLiteral(" · ") + durationText(context.seconds);
        }
        items.append({context.name == activeContext_ ? QStringLiteral("● ") + context.name : context.name, detail, context.name});
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this, remove, root = projectRoot_](const QVariant& value) {
        if (root != projectRoot_) {
            return;
        }
        const QString name = value.toString();
        const QList<WorkContext> stored = storedContexts(root);
        if (remove) {
            storeContexts(root, withoutContext(stored, name));
            statusBar()->showMessage(tr("Deleted context %1").arg(name), kStatusMs);
            return;
        }
        for (const auto& context : stored) {
            if (context.name == name) {
                applyContext(context);
                activateContext(name);
                return;
            }
        }
    });
    dialog->popup();
}

// 先關掉不在情境裡、也沒有未存變更的分頁，有未存變更的一律保留，不會遺失內容
// Close the tabs outside the context that have no unsaved changes first. Modified tabs always stay, so
// nothing is lost.
void MainWindow::applyContext(const WorkContext& context) {
    QList<CodeEditor*> close;
    int kept = 0;
    for (CodeEditor* editor : editors()) {
        if (context.files.contains(editor->filePath())) {
            continue;
        }
        if (editor->document()->isModified()) {
            ++kept;
        } else {
            close.append(editor);
        }
    }
    closeTabs(close);
    navigating_ = true;
    for (const QString& path : context.files) {
        if (CodeEditor* editor = QFileInfo(path).isFile() ? openFile(path) : nullptr) {
            EditingTools::restoreEditorState(editor, context.states.value(path).toObject().toVariantMap());
        }
    }
    if (CodeEditor* editor = context.current.isEmpty() ? nullptr : editorForPath(context.current)) {
        tabs_->setCurrentWidget(MarkdownPane::pageFor(editor));
    }
    navigating_ = false;
    if (kept > 0) {
        statusBar()->showMessage(tr("%n tab(s) with unsaved changes stayed open", nullptr, kept), kStatusMs);
    }
}

IssueBrowser* MainWindow::issues() {
    if (issues_ == nullptr) {
        issues_ = new IssueBrowser(this);
        connect(issues_, &IssueBrowser::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMs); });
    }
    issues_->setProjectRoot(projectRoot_);
    return issues_;
}

void MainWindow::openTask() {
    issues()->list(IssueScope::Mine, [this](const QList<IssueTask>& tasks) {
        chooseIssue(tr("Open task"), tasks, [this](const IssueTask& task) { switchToTask(taskContextName(task)); });
    });
}

// 選一個議題，讀出內文，再帶著它新增工作樹 / Choose an issue, read its text and take it into a new worktree.
void MainWindow::startOnIssue() {
    if (!git_->requireRepository()) {
        return;
    }
    issues()->list(IssueScope::Open, [this](const QList<IssueTask>& tasks) {
        chooseIssue(tr("Start an agent on an issue"), tasks, [this](const IssueTask& task) {
            issues_->read(task, [this, task](const QString& body) { git_->newWorktree({issueBranch(task), issuePrompt(task, body)}); });
        });
    });
}

void MainWindow::chooseIssue(const QString& title, const QList<IssueTask>& tasks, std::function<void(const IssueTask&)> then) {
    auto* dialog = new QuickOpenDialog(this, title);
    dialog->setKeepOrder(true);
    QList<QuickItem> items;
    for (qsizetype at = 0; at < tasks.size(); ++at) {
        items.append({taskContextName(tasks.at(at)), tasks.at(at).url, at});
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this, tasks, then = std::move(then), root = projectRoot_](const QVariant& value) {
        if (root == projectRoot_) {
            then(tasks.at(value.toLongLong()));
        }
    });
    dialog->popup();
}

// 先把開著的檔案存回目前的工作，再切到另一個工作的情境（沒有時建立空的）
// Save the open files into the current task first, then switch to the other task's context, creating an
// empty one when it has none.
void MainWindow::switchToTask(const QString& name) {
    if (!activeContext_.isEmpty()) {
        storeContexts(projectRoot_, withContext(storedContexts(projectRoot_), snapshot(activeContext_, editors(), currentEditor())));
    }
    const QList<WorkContext> stored = storedContexts(projectRoot_);
    WorkContext target{name, {}, {}, {}, QDateTime::currentDateTimeUtc()};
    bool known = false;
    for (const auto& context : stored) {
        if (context.name == name) {
            target = context;
            known = true;
        }
    }
    if (!known) {
        storeContexts(projectRoot_, withContext(stored, target));
    }
    applyContext(target);
    activateContext(name);
    statusBar()->showMessage(tr("Active task: %1").arg(name), kStatusMs);
}

}  // namespace je
