// MainWindow 的 Tasks & Contexts：把一組開啟的檔案存成有名字的情境，之後再載入。
// The Tasks & Contexts part of MainWindow: save a set of open files as a named context and load it later.

#include "ui/MainWindow.h"

#include "core/IssueTasks.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "core/WorkContexts.h"
#include "ui/CodeEditor.h"
#include "ui/DockerPanel.h"
#include "ui/EditingTools.h"
#include "ui/MarkdownPane.h"
#include "ui/QuickOpenDialog.h"

#include <QApplication>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcessEnvironment>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr int kTaskTimeoutMs = 30000;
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
    addAction(menu, tr("Open Task…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_N), [this] { openTask(); });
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
    const qint64 seconds = contextClock_.restart() / 1000;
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

// 議題透過 gh（GitHub）或 glab（GitLab）取得；登入與權杖完全交給它們，編輯器不碰任何憑證
// Issues come through gh (GitHub) or glab (GitLab). Sign-in and tokens stay with them; the editor never
// handles credentials.
void MainWindow::openTask() {
    if (projectRoot_.isEmpty()) {
        statusBar()->showMessage(tr("Open a project to list its issues"), kStatusMs);
        return;
    }
    auto* watcher = new QFutureWatcher<QList<IssueClient>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = projectRoot_] {
        watcher->deleteLater();
        const QList<IssueClient> clients = watcher->result();
        if (root != projectRoot_) {
            return;
        }
        if (clients.isEmpty()) {
            statusBar()->showMessage(tr("Install the GitHub CLI (gh) or GitLab CLI (glab) and sign in to list issues"), kStatusMs);
            return;
        }
        queryIssues(clients);
    });
    watcher->setFuture(QtConcurrent::run([root = projectRoot_] {
        const auto environment = QProcessEnvironment::systemEnvironment();
        QList<IssueClient> clients;
        for (const bool gitlab : {false, true}) {
            const QString program = trustedClient(gitlab ? QStringLiteral("glab") : QStringLiteral("gh"), environment, root);
            if (!program.isEmpty()) {
                clients.append({program, gitlab});
            }
        }
        return clients;
    }));
}

// 依序嘗試；前一個失敗（例如不是 GitHub 倉庫）就換下一個 / Try each in turn; when one fails, such as outside GitHub, use the next.
void MainWindow::queryIssues(QList<IssueClient> clients) {
    auto* runner = findChild<DockerRunner*>(QStringLiteral("taskRunner"));
    if (!runner) {
        runner = new DockerRunner(this);
        runner->setObjectName(QStringLiteral("taskRunner"));
    }
    if (clients.isEmpty() || runner->busy()) {
        return;
    }
    const IssueClient client = clients.takeFirst();
    statusBar()->showMessage(client.gitlab ? tr("Loading GitLab issues…") : tr("Loading GitHub issues…"), kStatusMs);
    runner->setWorkingDirectory(projectRoot_);
    runner->run({client.program}, client.gitlab ? gitlabIssueArguments() : githubIssueArguments(), kMaxIssueOutput, kTaskTimeoutMs,
                true, [this, client, clients, root = projectRoot_](bool ok, const QByteArray& output) {
        if (root != projectRoot_) {
            return;
        }
        const auto tasks = !ok ? std::nullopt : client.gitlab ? parseGitLabIssues(output) : parseGitHubIssues(output);
        if (tasks) {
            showTasks(*tasks);
        } else if (!clients.isEmpty()) {
            queryIssues(clients);
        } else {
            statusBar()->showMessage(tr("Issues could not be listed. Check the remote and the CLI sign-in status."), kStatusMs);
        }
    });
}

void MainWindow::showTasks(const QList<IssueTask>& tasks) {
    if (tasks.isEmpty()) {
        statusBar()->showMessage(tr("No open issues are assigned to you"), kStatusMs);
        return;
    }
    auto* dialog = new QuickOpenDialog(this, tr("Open task"));
    dialog->setKeepOrder(true);
    QList<QuickItem> items;
    for (const IssueTask& task : tasks) {
        items.append({taskContextName(task), task.url, taskContextName(task)});
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this, root = projectRoot_](const QVariant& value) {
        if (root == projectRoot_) {
            switchToTask(value.toString());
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
