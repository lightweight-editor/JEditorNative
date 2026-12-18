#include "core/IssueTasks.h"
#include "core/Settings.h"
#include "core/WorkContexts.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/QuickOpenDialog.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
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

    void loadingAContextKeepsUnsavedTabs() {
        QTemporaryDir dir;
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
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_COMPARE(openPaths(window), QStringList({"b.py", "c.py", "extra.py"}));
        actionFor(window, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_L))->trigger();
        QTRY_VERIFY(window.findChildren<je::QuickOpenDialog*>().size() == 1 && window.findChild<je::QuickOpenDialog*>() != popup);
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
