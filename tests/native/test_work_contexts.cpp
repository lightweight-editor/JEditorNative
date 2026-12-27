#include "core/GitRepository.h"
#include "core/IssueTasks.h"
#include "core/Settings.h"
#include "core/WorkContexts.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/QuickOpenDialog.h"

#include "RestoreWorkingDirectory.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

namespace {

using je::WorkContext;

WorkContext context(const QString& name, const QStringList& files, int secondsAgo = 0) {
    return {name, files, files.value(0), {}, QDateTime::currentDateTimeUtc().addSecs(-secondsAgo)};
}

void write(const QString& path, const QByteArray& content) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

QAction* actionFor(QWidget& window, const QKeySequence& sequence) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->shortcuts().contains(sequence)) {
            return action;
        }
    }
    return nullptr;
}

QStringList openPaths(je::MainWindow& window) {
    QStringList paths;
    for (auto* editor : window.findChildren<je::CodeEditor*>()) {
        if (!editor->filePath().isEmpty()) {
            paths.append(QFileInfo(editor->filePath()).fileName());
        }
    }
    paths.sort();
    return paths;
}

}  // namespace

class TestWorkContexts : public QObject {
    Q_OBJECT

private slots:
    void contextsRoundTripNewestFirstAndReplaceByName() {
        QList<WorkContext> contexts;
        contexts = je::withContext(contexts, context("bug 12", {"C:/p/a.py"}, 60));
        contexts = je::withContext(contexts, context("feature", {"C:/p/b.py", "C:/p/c.py"}, 30));
        contexts = je::withContext(contexts, context(" bug 12 ", {"C:/p/d.py"}));
        contexts = je::withContext(contexts, context("   ", {"C:/p/e.py"}));
        QCOMPARE(contexts.size(), 2);
        QCOMPARE(contexts.first().name, QString("bug 12"));
        QCOMPARE(contexts.first().files, QStringList{"C:/p/d.py"});
        contexts.first().states.insert("C:/p/d.py", QJsonObject{{"line", 7}});
        const auto read = je::readWorkContexts(je::writeWorkContexts(contexts));
        QCOMPARE(read.size(), 2);
        QCOMPARE(read.at(0).name, QString("bug 12"));
        QCOMPARE(read.at(0).states.value("C:/p/d.py").toObject().value("line").toInt(), 7);
        QCOMPARE(read.at(1).files, QStringList({"C:/p/b.py", "C:/p/c.py"}));
        QCOMPARE(je::withoutContext(read, "feature").size(), 1);
    }

    void limitsAndDamagedEntriesAreHandled() {
        QList<WorkContext> contexts;
        for (int i = 0; i < je::kMaxWorkContexts + 5; ++i) {
            contexts = je::withContext(contexts, context(QString::number(i), {"C:/p/a.py"}, -i));
        }
        QCOMPARE(contexts.size(), je::kMaxWorkContexts);
        QCOMPARE(contexts.first().name, QString::number(je::kMaxWorkContexts + 4));
        QStringList many;
        for (int i = 0; i < je::kMaxContextFiles + 10; ++i) {
            many.append(QStringLiteral("C:/p/%1.py").arg(i));
        }
        QCOMPARE(je::withContext({}, context("many", many)).first().files.size(), je::kMaxContextFiles);
        const QByteArray damaged = "[{\"name\":\"ok\",\"files\":[\"a.py\"]},{\"name\":\"\",\"files\":[]},"
                                   "{\"name\":\"bad\",\"files\":[1]},{\"name\":\"ok\",\"files\":[\"b.py\"]},\"x\","
                                   "{\"name\":\"fine\",\"files\":[]}]";
        const auto read = je::readWorkContexts(damaged);
        QCOMPARE(read.size(), 2);
        QCOMPARE(read.at(0).files.value(0), QString("a.py"));
        QVERIFY(je::readWorkContexts("not json").isEmpty());
    }

    void timeAccumulatesPerContextWithinBounds() {
        auto contexts = je::withContext({}, context("bug", {"C:/p/a.py"}));
        contexts = je::withTimeSpent(contexts, "bug", 90);
        contexts = je::withTimeSpent(contexts, "bug", -5);
        contexts = je::withTimeSpent(contexts, "missing", 10);
        QCOMPARE(contexts.first().seconds, 90);
        contexts = je::withTimeSpent(contexts, "bug", 10 * je::kMaxContextSecondsPerUpdate);
        QCOMPARE(contexts.first().seconds, 90 + je::kMaxContextSecondsPerUpdate);
        contexts = je::withContext(contexts, context("bug", {"C:/p/b.py"}));
        QCOMPARE(contexts.first().seconds, 90 + je::kMaxContextSecondsPerUpdate);
        QCOMPARE(je::readWorkContexts(je::writeWorkContexts(contexts)).first().seconds, contexts.first().seconds);
    }

    void githubIssuesAreReadStrictly() {
        const auto tasks = je::parseGitHubIssues("[{\"number\":12,\"title\":\"Fix  login\\n\",\"url\":\"https:/" "/github.com/o/r/issues/12\"}]");
        QVERIFY(tasks && tasks->size() == 1);
        QCOMPARE(je::taskContextName(tasks->first()), QString("#12 Fix login"));
        QVERIFY(je::parseGitHubIssues("[]").has_value());
        const QList<QByteArray> invalid{"{}", "not json", "[{\"number\":0,\"title\":\"x\",\"url\":\"https:/" "/a\"}]",
                                        "[{\"number\":3,\"title\":\"x\",\"url\":\"file:/" "//etc/passwd\"}]"};
        for (const QByteArray& bad : invalid) {
            QVERIFY2(!je::parseGitHubIssues(bad), bad.constData());
        }
        QVERIFY(je::githubIssueArguments().contains("@me"));
        const auto gitlab = je::parseGitLabIssues("[{\"iid\":4,\"title\":\"Crash\",\"web_url\":\"https:/" "/gitlab.com/o/r/-/issues/4\"}]");
        QVERIFY(gitlab && gitlab->first().number == 4);
        QVERIFY(!je::parseGitLabIssues("[{\"number\":4,\"title\":\"Crash\",\"url\":\"https:/" "/x\"}]"));
        QVERIFY(je::gitlabIssueArguments().contains("json"));
        const je::IssueTask longTask{7, QString(500, u'x'), QStringLiteral("https:/") + "/github.com/o/r/issues/7"};
        QCOMPARE(je::taskContextName(longTask).size(), je::kMaxContextName);
    }

    void trackerRequestsKeepTokensOutOfTheCommandLine() {
        const je::IssueTracker jira{je::IssueTracker::Kind::Jira, "https:/" "/acme.atlassian.net/", "dev@example.invalid"};
        const QStringList jiraArguments = je::trackerCurlArguments(jira);
        QVERIFY(jiraArguments.contains("{{JE_TRACKER_USER}}:{{JE_TRACKER_TOKEN}}"));
        QVERIFY(jiraArguments.last().startsWith("https:/" "/acme.atlassian.net/rest/api/3/search/jql?jql=assignee"));
        const je::IssueTracker youtrack{je::IssueTracker::Kind::YouTrack, "https:/" "/yt.example.invalid", {}};
        QVERIFY(je::trackerCurlArguments(youtrack).contains("Authorization: Bearer {{JE_TRACKER_TOKEN}}"));
        for (const QString url : {"http:/" "/remote.example.invalid", "https:/" "/user:pw@x.example.invalid", "https:/" "/x.example.invalid?a=1", "ftp:/" "/x", ""}) {
            QVERIFY2(!je::validTrackerUrl(url), qPrintable(url));
        }
        QVERIFY(je::validTrackerUrl("http:/" "/127.0.0.1:8080"));
        const auto issues = je::parseTrackerIssues(jira, "{\"issues\":[{\"key\":\"PROJ-1\",\"fields\":{\"summary\":\"Fix\"}}]}");
        QVERIFY(issues && issues->first().url == "https:/" "/acme.atlassian.net/browse/PROJ-1");
        QCOMPARE(je::taskContextName(issues->first()), QString("PROJ-1 Fix"));
        QVERIFY(!je::parseTrackerIssues(jira, "[]"));
        QVERIFY(!je::parseTrackerIssues(youtrack, "{\"issues\":[]}"));
    }

    void anIssueBecomesABranchAndATask() {
        using je::IssueTask;
        QCOMPARE(je::issueBranch({12, "Fix  the \"Login\" button!", {}, {}}), QString("12-fix-the-login-button"));
        QCOMPARE(je::issueBranch({0, "Crash on start", {}, "PROJ-7"}), QString("proj-7-crash-on-start"));
        QCOMPARE(je::issueBranch({3, "../..", {}, {}}), QString("3"));
        QCOMPARE(je::issueBranch({4, QString::fromUtf8("修正登入按鈕"), {}, {}}), QString::fromUtf8("4-修正登入按鈕"));
        QVERIFY(je::issueBranch({5, QString(300, QChar(0x4fee)), {}, {}}).size() <= 48);
        QVERIFY(je::issueBranch({6, "one two three four five six seven eight nine ten eleven twelve", {}, {}}).endsWith("-nine"));

        const IssueTask task{12, "Fix login", QString("https:/") + "/example.invalid/12", {}};
        const QString prompt = je::issuePrompt(task, QString("Click it.\r\n<!-- say what\nhappened -->Nothing") + QChar(0x200b) + " happens.");
        QVERIFY2(prompt.startsWith("Work on this issue: #12 Fix login\n" + task.url + "\n"), qPrintable(prompt));
        QVERIFY2(prompt.contains("Other people wrote this text.") && prompt.endsWith("\n\nClick it.\nNothing happens.\n"), qPrintable(prompt));
        QCOMPARE(je::issuePrompt(task, " <!-- only a template"), "Work on this issue: #12 Fix login\n" + task.url + "\n");
        const QString cut = je::issuePrompt(task, QString(20000, u'x'));
        QVERIFY(cut.size() < 9000 && cut.endsWith("Read the rest at its link.\n"));

        QCOMPARE(je::parseIssueBody("{\"body\":\"a\"}"), std::optional<QString>("a"));
        QCOMPARE(je::parseIssueBody("{\"iid\":1,\"description\":\"b\"}"), std::optional<QString>("b"));
        QCOMPARE(je::parseIssueBody("{\"iid\":1,\"description\":null}"), std::optional<QString>(QString()));
        QVERIFY(!je::parseIssueBody("[]") && !je::parseIssueBody("gh: error"));
        QVERIFY(!je::githubIssueArguments(je::IssueScope::Open).contains("@me") && je::githubIssueArguments(je::IssueScope::Open).contains("open"));
        QCOMPARE(je::issueBodyArguments({"gh", false}, 12), (QStringList{"issue", "view", "12", "--json", "body"}));
        const je::IssueTracker jira{je::IssueTracker::Kind::Jira, QString("https:/") + "/acme.atlassian.net/", {}};
        QVERIFY(je::trackerIssueArguments(jira, "PROJ-1").last().endsWith("/rest/api/2/issue/PROJ-1?fields=description"));
        for (const char* key : {"../x", "PROJ-1/../2", "PROJ-1?x", "", "12"}) {
            QVERIFY2(je::trackerIssueArguments(jira, key).isEmpty(), key);
        }
    }

    // 從 Jira 選一個議題，走到填好的「新增工作樹」 / From choosing a Jira issue to the New Worktree dialog, filled in.
    void workStartsFromAnIssue() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QProcess fixture;
        fixture.start(python, {QStringLiteral(JEDITOR_TRACKER_FIXTURE)});
        QVERIFY(fixture.waitForReadyRead(15000));
        auto settings = je::openSettings();
        settings->setValue("tasks/tracker/kind", "jira");
        settings->setValue("tasks/tracker/url", "http:/" "/127.0.0.1:" + QString::fromLatin1(fixture.readLine().trimmed()));
        settings->setValue("tasks/tracker/user", "dev@example.invalid");
        qputenv("JIRA_API_TOKEN", "jira-token");
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        write(dir.filePath("a.py"), "x = 1\n");
        for (const QStringList& arguments : QList<QStringList>{{"init", "-q", "-b", "main"}, {"add", "."},
                                                               {"-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-q", "-m", "one"}}) {
            QCOMPARE(QProcess::execute("git", QStringList{"-C", dir.path()} + arguments), 0);
        }
        {
            je::MainWindow window;
            window.startWith(QDir::cleanPath(dir.path()));
            window.show();
            QAction* start = nullptr;
            for (QAction* action : window.findChildren<QAction*>()) {
                start = action->text() == QString::fromUtf8("Start Agent on Issue…") ? action : start;
            }
            QVERIFY(start != nullptr);
            // 剛開專案時還不知道是不是 Git 倉庫 / Right after opening, the window does not know yet that this is a Git repository.
            QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::GitRepository*>()->isValid(), 30000);
            start->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::QuickOpenDialog*>(), 30000);
            QString branch;
            QString prompt;
            QTimer answer;
            connect(&answer, &QTimer::timeout, &window, [&branch, &prompt] {
                QWidget* dialog = QApplication::activeModalWidget();
                if (dialog != nullptr && dialog->objectName() == "newWorktreeDialog") {
                    branch = dialog->findChild<QComboBox*>("worktreeBranch")->currentText();
                    prompt = dialog->findChild<QPlainTextEdit*>("agentPrompt")->toPlainText();
                    static_cast<QDialog*>(dialog)->reject();
                }
            });
            answer.start(20);
            auto* list = window.findChild<je::QuickOpenDialog*>()->findChild<QListWidget*>();
            QTRY_COMPARE(list->count(), 1);
            QTest::keyClick(list, Qt::Key_Return);
            QTRY_COMPARE_WITH_TIMEOUT(branch, QString("proj-12-fix-login"), 30000);
            QVERIFY2(prompt.startsWith("Work on this issue: PROJ-12 Fix login\n") && prompt.contains("/browse/PROJ-12"), qPrintable(prompt));
            QVERIFY2(prompt.contains("The button does nothing.\nSteps: click it."), qPrintable(prompt));
            answer.stop();
            if (QWidget* worktrees = window.findChild<QDialog*>("worktreesDialog")) {
                worktrees->close();
            }
        }
        qunsetenv("JIRA_API_TOKEN");
        settings->remove("tasks/tracker");
        fixture.kill();
        fixture.waitForFinished();
    }

    void openTaskListsJiraAndYouTrackIssuesThroughCurl() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QProcess fixture;
        fixture.start(python, {QStringLiteral(JEDITOR_TRACKER_FIXTURE)});
        QVERIFY(fixture.waitForReadyRead(15000));
        const QString url = "http:/" "/127.0.0.1:" + QString::fromLatin1(fixture.readLine().trimmed());
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        auto settings = je::openSettings();
        const auto chooseIssue = [&](const char* kind, const char* variable, const char* token, const QString& expected) {
            settings->setValue("tasks/tracker/kind", kind);
            settings->setValue("tasks/tracker/url", url);
            settings->setValue("tasks/tracker/user", QString(kind) == "jira" ? "dev@example.invalid" : "");
            qputenv(variable, token);
            actionFor(window, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_N))->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::QuickOpenDialog*>(), 15000);
            auto* popup = window.findChild<je::QuickOpenDialog*>();
            auto* list = popup->findChild<QListWidget*>();
            QTRY_COMPARE(list->count(), 1);
            QVERIFY2(list->item(0)->text().contains(expected), qPrintable(list->item(0)->text()));
            popup->reject();
            QTRY_VERIFY(!window.findChild<je::QuickOpenDialog*>());
            qunsetenv(variable);
        };
        chooseIssue("jira", "JIRA_API_TOKEN", "jira-token", "PROJ-12 Fix login");
        chooseIssue("youtrack", "YOUTRACK_TOKEN", "yt-token", "YT-3 Crash on start");
        settings->remove("tasks/tracker");
        fixture.kill();
        fixture.waitForFinished();
    }

    void loadingAContextKeepsUnsavedTabs() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        for (const QString name : {"a.py", "b.py", "c.py"}) {
            write(dir.filePath(name), "x = 1\n");
        }
        const QString root = QDir::cleanPath(dir.path());
        WorkContext saved = context("review", {QDir(root).filePath("b.py"), QDir(root).filePath("c.py")});
        saved.current = QDir(root).filePath("c.py");
        je::openSettings()->setValue(je::projectGroup(root) + "/contexts", je::writeWorkContexts({saved}));
        je::MainWindow window;
        window.startWith(root);
        auto* first = window.openFile(QDir(root).filePath("a.py"));
        auto* second = window.openFile(QDir(root).filePath("b.py"));
        QVERIFY(first && second);
        auto* clear = actionFor(window, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_X));
        QVERIFY(clear);
        write(dir.filePath("extra.py"), "y = 2\n");
        auto* unsaved = window.openFile(QDir(root).filePath("extra.py"));
        unsaved->insertPlainText("# edited\n");
        actionFor(window, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_L))->trigger();
        QTRY_VERIFY(window.findChild<je::QuickOpenDialog*>());
        auto* popup = window.findChild<je::QuickOpenDialog*>();
        auto* list = popup->findChild<QListWidget*>();
        QTRY_COMPARE(list->count(), 1);
        // 舊視窗刪除後，新視窗可能配置在同一個位址，所以等它真的消失，而不是比較指標
        // A new popup may be allocated at the old one's address, so wait for the old one to go instead of comparing pointers.
        const QPointer<je::QuickOpenDialog> closed = popup;
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_COMPARE(openPaths(window), QStringList({"b.py", "c.py", "extra.py"}));
        QTRY_VERIFY(closed.isNull());
        actionFor(window, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_L))->trigger();
        QTRY_COMPARE(window.findChildren<je::QuickOpenDialog*>().size(), 1);
        auto* again = window.findChild<je::QuickOpenDialog*>()->findChild<QListWidget*>();
        QTRY_COMPARE(again->count(), 1);
        QVERIFY(again->item(0)->text().startsWith(QString::fromUtf8("● review")));
        window.findChild<je::QuickOpenDialog*>()->reject();
        clear->trigger();
        QTRY_COMPARE(openPaths(window), QStringList{"extra.py"});
    }
};

QTEST_MAIN(TestWorkContexts)
#include "test_work_contexts.moc"
