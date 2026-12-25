#include "ui/IssueBrowser.h"

#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/DockerPanel.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcessEnvironment>
#include <QSettings>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kTimeoutMs = 30000;
constexpr char kTrackerKindKey[] = "tasks/tracker/kind";
constexpr char kTrackerUrlKey[] = "tasks/tracker/url";
constexpr char kTrackerUserKey[] = "tasks/tracker/user";

// Jira 或 YouTrack 的網址與帳號存在設定，權杖不存 / A Jira or YouTrack URL and user are saved; the token never is.
std::optional<IssueTracker> configuredTracker() {
    const auto settings = openSettings();
    const QString kind = settings->value(kTrackerKindKey).toString();
    if (kind != QLatin1String("jira") && kind != QLatin1String("youtrack")) {
        return {};
    }
    IssueTracker tracker{kind == QLatin1String("jira") ? IssueTracker::Kind::Jira : IssueTracker::Kind::YouTrack,
                         settings->value(kTrackerUrlKey).toString(), settings->value(kTrackerUserKey).toString()};
    return validTrackerUrl(tracker.url) ? std::optional<IssueTracker>(tracker) : std::nullopt;
}

struct Programs {
    QList<IssueClient> clients;
    QString curl;
};

// 目前目錄就是專案，不能用專案裡的同名程式；逐一檢查 PATH 放到工作執行緒
// The current directory is the project, so a program of the same name inside it is never used. Checking every PATH folder runs on a worker.
Programs findPrograms(bool tracker, const QString& root) {
    const auto environment = QProcessEnvironment::systemEnvironment();
    if (tracker) {
        return {{}, trustedClient(QStringLiteral("curl"), environment, root)};
    }
    Programs found;
    for (const bool gitlab : {false, true}) {
        const QString program = trustedClient(gitlab ? QStringLiteral("glab") : QStringLiteral("gh"), environment, root);
        if (!program.isEmpty()) {
            found.clients.append({program, gitlab});
        }
    }
    return found;
}

}  // namespace

IssueBrowser::IssueBrowser(QWidget* window) : QObject(window), window_(window), runner_(new DockerRunner(this)) {}

void IssueBrowser::setProjectRoot(const QString& root) {
    root_ = root;
    source_ = {};
}

void IssueBrowser::list(IssueScope scope, Listed then) {
    if (root_.isEmpty()) {
        emit message(tr("Open a project to list its issues"));
        return;
    }
    const std::optional<IssueTracker> tracker = configuredTracker();
    // 先找 curl 再問權杖，找不到時不必白輸入 / Find curl before asking for a token, so that none is typed in vain.
    auto* watcher = new QFutureWatcher<Programs>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, tracker, scope, then = std::move(then), root = root_] {
        watcher->deleteLater();
        const Programs found = watcher->result();
        if (root != root_) {
            return;
        }
        if (tracker) {
            found.curl.isEmpty() ? emit message(tr("curl.exe was not found on PATH.")) : askTracker(*tracker, found.curl, then);
        } else if (found.clients.isEmpty()) {
            emit message(tr("Install the GitHub CLI (gh) or GitLab CLI (glab) and sign in to list issues"));
        } else {
            askClients(found.clients, scope, then);
        }
    });
    watcher->setFuture(QtConcurrent::run([isTracker = tracker.has_value(), root = root_] { return findPrograms(isTracker, root); }));
}

// 依序嘗試；前一個失敗（例如不是 GitHub 倉庫）就換下一個 / Try each in turn; when one fails, such as outside GitHub, use the next.
void IssueBrowser::askClients(QList<IssueClient> clients, IssueScope scope, const Listed& then) {
    if (clients.isEmpty() || runner_->busy()) {
        return;
    }
    const IssueClient client = clients.takeFirst();
    emit message(client.gitlab ? tr("Loading GitLab issues…") : tr("Loading GitHub issues…"));
    runner_->setWorkingDirectory(root_);
    runner_->setEnvironment(QProcessEnvironment::systemEnvironment());
    runner_->run({client.program}, client.gitlab ? gitlabIssueArguments(scope) : githubIssueArguments(scope), kMaxIssueOutput, kTimeoutMs, true,
                 [this, client, clients, scope, then, root = root_](bool ok, const QByteArray& output) {
        if (root != root_) {
            return;
        }
        const auto tasks = !ok ? std::nullopt : client.gitlab ? parseGitLabIssues(output) : parseGitHubIssues(output);
        if (tasks) {
            source_ = {client, {}, {}};
            tasks->isEmpty() && scope == IssueScope::Open ? emit message(tr("There are no open issues")) : answer(*tasks, then);
        } else if (!clients.isEmpty()) {
            askClients(clients, scope, then);
        } else {
            emit message(tr("Issues could not be listed. Check the remote and the CLI sign-in status."));
        }
    });
}

bool IssueBrowser::authorize(const IssueTracker& tracker) {
    QString token = qEnvironmentVariable(tracker.kind == IssueTracker::Kind::Jira ? "JIRA_API_TOKEN" : "YOUTRACK_TOKEN");
    if (token.isEmpty()) {
        token = tokens_.value(tracker.url);
    }
    if (token.isEmpty()) {
        bool ok = false;
        token = QInputDialog::getText(window_, tr("Issue Tracker"), tr("API token for %1 (kept until the editor closes):").arg(tracker.url), QLineEdit::Password, {}, &ok);
        if (!ok || token.isEmpty()) {
            return false;
        }
        tokens_.insert(tracker.url, token);
    }
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QLatin1String(kTrackerTokenVariable), token);
    environment.insert(QLatin1String(kTrackerUserVariable), tracker.user);
    runner_->setWorkingDirectory({});
    runner_->setEnvironment(environment);
    return true;
}

void IssueBrowser::askTracker(const IssueTracker& tracker, const QString& curl, const Listed& then) {
    if (runner_->busy() || !authorize(tracker)) {
        return;
    }
    emit message(tr("Loading issues from %1…").arg(tracker.url));
    runner_->run({curl}, trackerCurlArguments(tracker), kMaxIssueOutput, kTimeoutMs, true, [this, tracker, curl, then, root = root_](bool ok, const QByteArray& output) {
        const auto tasks = ok ? parseTrackerIssues(tracker, output) : std::nullopt;
        if (root != root_) {
            return;
        }
        if (!tasks) {
            tokens_.remove(tracker.url);
            emit message(tr("The issue tracker did not answer. Check the URL and token."));
            return;
        }
        source_ = {{}, tracker, curl};
        answer(*tasks, then);
    });
}

void IssueBrowser::answer(const QList<IssueTask>& tasks, const Listed& then) {
    tasks.isEmpty() ? emit message(tr("No open issues are assigned to you")) : then(tasks);
}

void IssueBrowser::read(const IssueTask& task, std::function<void(const QString& body)> then) {
    const std::optional<IssueTracker> tracker = source_.tracker;
    const QStringList program{tracker ? source_.curl : source_.client.program};
    const QStringList arguments = tracker ? trackerIssueArguments(*tracker, task.key) : issueBodyArguments(source_.client, task.number);
    if (program.first().isEmpty() || arguments.isEmpty() || runner_->busy() || (tracker && !authorize(*tracker))) {
        return;
    }
    emit message(tr("Reading %1…").arg(taskContextName(task)));
    runner_->run(program, arguments, kMaxIssueOutput, kTimeoutMs, true, [this, tracker, then = std::move(then), root = root_](bool ok, const QByteArray& output) {
        if (root != root_) {
            return;
        }
        const std::optional<QString> body = !ok ? std::nullopt : tracker ? parseTrackerBody(*tracker, output) : parseIssueBody(output);
        // 標題和連結已經有了，讀不到內文也能開始 / The title and link are known, so work can start without the text.
        emit message(body ? QString() : tr("The issue's text could not be read; only its title and link are filled in"));
        then(body.value_or(QString()));
    });
}

void IssueBrowser::configure() {
    QDialog dialog(window_);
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

}  // namespace je
