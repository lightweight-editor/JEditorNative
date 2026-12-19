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
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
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
constexpr char kTrackerKindKey[] = "tasks/tracker/kind";
constexpr char kTrackerUrlKey[] = "tasks/tracker/url";
constexpr char kTrackerUserKey[] = "tasks/tracker/user";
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
    addAction(menu, tr("Configure Issue Tracker…"), QKeySequence(), [this] { configureTracker(); });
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

// 議題透過 gh（GitHub）或 glab（GitLab）取得；登入與權杖完全交給它們，編輯器不碰任何憑證
// Issues come through gh (GitHub) or glab (GitLab). Sign-in and tokens stay with them; the editor never
// handles credentials.
void MainWindow::openTask() {
    if (projectRoot_.isEmpty()) {
        statusBar()->showMessage(tr("Open a project to list its issues"), kStatusMs);
        return;
    }
    if (const auto tracker = configuredTracker()) {
        queryTracker(*tracker);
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

// Jira 或 YouTrack 的網址與帳號存在設定，權杖不存 / A Jira or YouTrack URL and user are saved; the token never is.
std::optional<IssueTracker> MainWindow::configuredTracker() const {
    const auto settings = openSettings();
    const QString kind = settings->value(kTrackerKindKey).toString();
    if (kind != QLatin1String("jira") && kind != QLatin1String("youtrack")) {
        return {};
    }
    IssueTracker tracker{kind == QLatin1String("jira") ? IssueTracker::Kind::Jira : IssueTracker::Kind::YouTrack,
                         settings->value(kTrackerUrlKey).toString(), settings->value(kTrackerUserKey).toString()};
    return validTrackerUrl(tracker.url) ? std::optional<IssueTracker>(tracker) : std::nullopt;
}

void MainWindow::configureTracker() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Issue Tracker"));
    auto* form = new QFormLayout(&dialog);
    auto* kind = new QComboBox(&dialog);
    kind->addItems({tr("GitHub or GitLab (gh / glab)"), QStringLiteral("Jira"), QStringLiteral("YouTrack")});
    auto* url = new QLineEdit(&dialog);
    auto* user = new QLineEdit(&dialog);
    url->setPlaceholderText(QStringLiteral("https://example.atlassian.net"));
    user->setPlaceholderText(tr("Jira Cloud email; leave empty for a personal access token"));
    const auto settings = openSettings();
    const QString stored = settings->value(kTrackerKindKey).toString();
    kind->setCurrentIndex(stored == QLatin1String("jira") ? 1 : stored == QLatin1String("youtrack") ? 2 : 0);
    url->setText(settings->value(kTrackerUrlKey).toString());
    user->setText(settings->value(kTrackerUserKey).toString());
    form->addRow(tr("Tracker:"), kind);
    form->addRow(tr("Server URL:"), url);
    form->addRow(tr("User:"), user);
    auto* note = new QLabel(tr("Tokens come from JIRA_API_TOKEN or YOUTRACK_TOKEN, or are asked once per session and never saved."), &dialog);
    note->setWordWrap(true);
    form->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (kind->currentIndex() == 0 || validTrackerUrl(url->text().trimmed())) {
            dialog.accept();
        } else {
            QMessageBox::warning(&dialog, tr("Issue Tracker"), tr("Enter an https:// server URL without a path query."));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    static const char* const kinds[] = {"", "jira", "youtrack"};
    settings->setValue(kTrackerKindKey, QLatin1String(kinds[kind->currentIndex()]));
    settings->setValue(kTrackerUrlKey, url->text().trimmed());
    settings->setValue(kTrackerUserKey, user->text().trimmed());
}

void MainWindow::queryTracker(const IssueTracker& tracker) {
    // 先找 curl 再問權杖，找不到時不必白輸入；目前目錄就是專案：和 gh、glab 一樣不接受專案裡的同名程式，
    // 逐一檢查 PATH 放到工作執行緒
    // Find curl before asking for a token, so none is typed in vain. The current directory is the project:
    // as for gh and glab, a same-named program inside the project is never used. Checking every PATH folder
    // runs on a worker thread.
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, tracker, root = projectRoot_] {
        watcher->deleteLater();
        if (root != projectRoot_) {
            return;
        }
        const QString curl = watcher->result();
        if (curl.isEmpty()) {
            statusBar()->showMessage(tr("curl.exe was not found on PATH."), kStatusMs);
            return;
        }
        runTrackerQuery(tracker, curl);
    });
    watcher->setFuture(QtConcurrent::run([root = projectRoot_] {
        return trustedClient(QStringLiteral("curl"), QProcessEnvironment::systemEnvironment(), root);
    }));
}

void MainWindow::runTrackerQuery(const IssueTracker& tracker, const QString& curl) {
    auto* runner = findChild<DockerRunner*>(QStringLiteral("trackerRunner"));
    if (runner != nullptr && runner->busy()) {
        return;
    }
    const bool jira = tracker.kind == IssueTracker::Kind::Jira;
    QString token = qEnvironmentVariable(jira ? "JIRA_API_TOKEN" : "YOUTRACK_TOKEN");
    if (token.isEmpty()) {
        token = trackerTokens_.value(tracker.url);
    }
    if (token.isEmpty()) {
        bool ok = false;
        token = QInputDialog::getText(this, tr("Issue Tracker"), tr("API token for %1 (kept until the editor closes):").arg(tracker.url),
                                      QLineEdit::Password, {}, &ok);
        if (!ok || token.isEmpty()) {
            return;
        }
        trackerTokens_.insert(tracker.url, token);
    }
    if (!runner) {
        runner = new DockerRunner(this);
        runner->setObjectName(QStringLiteral("trackerRunner"));
    }
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QLatin1String(kTrackerTokenVariable), token);
    environment.insert(QLatin1String(kTrackerUserVariable), tracker.user);
    runner->setEnvironment(environment);
    statusBar()->showMessage(tr("Loading issues from %1…").arg(tracker.url), kStatusMs);
    runner->run({curl}, trackerCurlArguments(tracker), kMaxIssueOutput, kTaskTimeoutMs, true,
                [this, tracker, root = projectRoot_](bool ok, const QByteArray& output) {
        const auto tasks = ok ? parseTrackerIssues(tracker, output) : std::nullopt;
        if (root != projectRoot_) {
            return;
        }
        if (!tasks) {
            trackerTokens_.remove(tracker.url);
            statusBar()->showMessage(tr("The issue tracker did not answer. Check the URL and token."), kStatusMs);
            return;
        }
        showTasks(*tasks);
    });
}

}  // namespace je
