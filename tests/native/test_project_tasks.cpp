#include "core/ProjectTasks.h"

#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr qint64 kStarted = 1710000000000;

bool save(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestProjectTasks : public QObject {
    Q_OBJECT

private slots:
    void checkpointsReplaceElapsedTimeAndRemainStoppedAfterReload() {
        QTemporaryDir dir;
        const auto file = dir.filePath("one/tasks.json");
        auto book = je::ProjectTasks::update(file, [](auto& tasks) {
            return tasks.add("a", "  排版  ", "align", je::TaskStatus::Open, {"ui.cpp", 17, 6})
                && tasks.record("a", {"work", kStarted, 15000, false, {}})
                && tasks.record("a", {"review", kStarted - 1000, 60000, true, "note"});
        });
        QVERIFY2(book.error().isEmpty(), qPrintable(book.error()));
        QCOMPARE(book.totalMs(), 75000);
        book = je::ProjectTasks::update(file, [](auto& tasks) {
            return tasks.record("a", {"work", kStarted, 30250, false, {}});
        });
        QCOMPARE(book.totalMs(), 90250);
        const auto restored = je::ProjectTasks::load(file);
        QCOMPARE(restored.items().size(), 1);
        const auto& item = restored.items().first();
        QCOMPARE(item.title, "排版");
        QCOMPARE(item.context.path, "ui.cpp");
        QCOMPARE(item.context.line, 17);
        QCOMPARE(item.context.column, 6);
        QCOMPARE(item.entries.size(), 2);
        QCOMPARE(item.entries.first().durationMs, 30250);
        QCOMPARE(item.entries.last().note, "note");
        QCOMPARE(item.totalMs, 90250);
        QCOMPARE(restored.totalMs(), 90250);
    }

    void staleEditsAndTimeEntriesDoNotOverwriteAnotherTask() {
        je::ProjectTasks tasks;
        QVERIFY(tasks.add("a", "First", {}, je::TaskStatus::Open));
        QVERIFY(tasks.add("b", "Second", {}, je::TaskStatus::Open));
        QVERIFY(!tasks.add("a", "Duplicate", {}, je::TaskStatus::Open));
        QVERIFY(!tasks.edit("missing", "Stale", {}, je::TaskStatus::Done));
        QVERIFY(!tasks.edit("b", "  ", {}, je::TaskStatus::Done));
        QVERIFY(!tasks.record("a", {"bad", kStarted, -1, true, {}}));
        QVERIFY(tasks.record("a", {"q", kStarted, 1000, false, {}}));
        QVERIFY(!tasks.record("a", {"q", kStarted, 500, false, {}}));
        QVERIFY(!tasks.record("a", {"q", kStarted + 1, 2000, false, {}}));
        QVERIFY(tasks.edit("a", "Complete", "done", je::TaskStatus::Done));
        QVERIFY(!tasks.record("a", {"new", kStarted, 1000, false, {}}));
        QVERIFY(tasks.record("a", {"after", kStarted, 300000, true, "reviewed"}));
        QCOMPARE(tasks.totalMs(), 301000);
        QCOMPARE(tasks.items().at(tasks.indexOf("b")).title, "Second");
        QVERIFY(tasks.removeEntry("a", "q"));
        QCOMPARE(tasks.totalMs(), 300000);
        QVERIFY(tasks.remove("a"));
        QCOMPARE(tasks.totalMs(), 0);
        QCOMPARE(tasks.indexOf("b"), 0);
    }

    void contextIsRelativeAndCannotEscapeTheProject() {
        QTemporaryDir dir;
        QTemporaryDir other;
        const auto file = dir.filePath("text.txt");
        QVERIFY(save(file, "line"));
        const auto point = je::captureTaskLocation(dir.path(), {file, 2, 5});
        QCOMPARE(point.path, "text.txt");
        QCOMPARE(je::resolveTaskLocation(dir.path(), point).path, file);
        QVERIFY(je::captureTaskLocation(other.path(), {file, 2, 5}).path.isEmpty());
        for (const auto& name : QStringList{"../other", "sub/../../other", "C:relative", "//host/share", "/root", "a\\b"}) {
            QVERIFY(je::resolveTaskLocation(dir.path(), {name, 0, 1}).path.isEmpty());
            je::ProjectTasks tasks;
            QVERIFY(!tasks.add("a", "Task", {}, je::TaskStatus::Open, {name, 1, 2}));
        }
    }

    void unknownBrokenOrOversizedDocumentsAreNeverOverwritten() {
        QTemporaryDir dir;
        const auto file = dir.filePath("tasks.json");
        const QList<QByteArray> inputs{
            "{broken", R"({"version":3,"tasks":[]})", R"({"version":1,"tasks":"not an array"})",
            R"({"version":1,"tasks":[{"title":"lost","id":"abc","entries":[{}]}]})",
            QByteArray(je::ProjectTasks::kMaxFileBytes + 1, 'x')};
        for (const auto& data : inputs) {
            QVERIFY(save(file, data));
            const auto result = je::ProjectTasks::update(file, [](auto& tasks) {
                return tasks.add("task", "New", {}, je::TaskStatus::Open);
            });
            QVERIFY(!result.error().isEmpty());
            QCOMPARE(read(file), data);
        }
    }

    void conflictsAndCancellationPreserveThePreviousVersion() {
        QTemporaryDir dir;
        const auto file = dir.filePath("tasks.json");
        const auto add = [](auto& tasks) { return tasks.add("id", "Draft", {}, je::TaskStatus::Open); };
        QLockFile lock(file + ".lock");
        QVERIFY(lock.tryLock());
        QVERIFY(!je::ProjectTasks::update(file, add).error().isEmpty());
        lock.unlock();
        const auto before = je::ProjectTasks::update(file, add);
        QVERIFY(before.error().isEmpty());
        const auto bytes = read(file);
        QVERIFY(!je::ProjectTasks::update(file, add).error().isEmpty());
        const std::atomic_bool cancelled{true};
        QVERIFY(!je::ProjectTasks::load(file, &cancelled).error().isEmpty());
        QCOMPARE(bytes, read(file));
        const auto out = dir.filePath("time.csv");
        QVERIFY(save(out, "original"));
        QVERIFY(!before.exportCsv(out, &cancelled).isEmpty());
        QCOMPARE(read(out), "original");
    }

    void csvIncludesTotalsEscapesQuotesAndDefusesFormulas() {
        QTemporaryDir dir;
        const auto file = dir.filePath("time.csv");
        je::ProjectTasks tasks;
        QVERIFY(tasks.add("a", "=SUM(2,3)", {}, je::TaskStatus::Open));
        QVERIFY(tasks.record("a", {"d", kStarted, 1234, false, {}}));
        QVERIFY(tasks.record("a", {"e", kStarted + 1, 5000, true, "  +\"formula\""}));
        QVERIFY(tasks.exportCsv(file).isEmpty());
        const auto csv = read(file);
        QVERIFY(csv.contains("\"'=SUM(2,3)\""));
        QVERIFY(csv.contains("\"'  +\"\"formula\"\"\""));
        QVERIFY(csv.contains("1234"));
        QVERIFY(csv.contains("6234"));
        QVERIFY(csv.contains("manual") && csv.contains("timer"));
    }
};

QTEST_GUILESS_MAIN(TestProjectTasks)
#include "test_project_tasks.moc"
