#include "core/LocalHistory.h"

#include <QDir>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

namespace {

const QDateTime kStart = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::UTC);

je::HistoryEvent change(const QString& path, qint64 offsetMs, const QString& label = {}) {
    return {path, {QStringLiteral("rev"), kStart.addMSecs(offsetMs), label}, QStringLiteral("previous")};
}

QStringList files(const je::HistoryChangeSet& set) {
    QStringList result;
    for (const auto& item : set.events) {
        result.append(item.filePath);
    }
    return result;
}

}  // namespace

class TestRecentChanges : public QObject {
    Q_OBJECT

private slots:
    void projectEventsAreNewestFirstAndSkipFirstRevisions() {
        QTemporaryDir store;
        QTemporaryDir project;
        QTemporaryDir elsewhere;
        je::LocalHistory history(store.path());
        const QString a = project.filePath("a.py");
        const QString b = QDir(project.path()).filePath("pkg/b.py");
        const QString outside = elsewhere.filePath("c.py");
        QVERIFY(history.record(a, "a1", {}, kStart));
        QVERIFY(history.record(b, "b1", {}, kStart.addMSecs(500)));
        QVERIFY(history.record(a, "a2", {}, kStart.addSecs(1)));
        QVERIFY(history.record(b, "b2", {}, kStart.addSecs(2)));
        QVERIFY(history.record(outside, "c1", {}, kStart));
        QVERIFY(history.record(outside, "c2", {}, kStart.addSecs(3)));
        QVERIFY(history.record(project.filePath("new.py"), "n1", QStringLiteral("Before refactoring"), kStart.addSecs(4)));

        const auto events = history.projectEvents(project.path(), 100);
        QCOMPARE(events.size(), 3);
        QCOMPARE(events.at(0).revision.label, QStringLiteral("Before refactoring"));
        QVERIFY(events.at(0).previousStorePath.isEmpty());
        QCOMPARE(QFileInfo(events.at(1).filePath).fileName(), QStringLiteral("b.py"));
        QCOMPARE(QFileInfo(events.at(2).filePath).fileName(), QStringLiteral("a.py"));
        QVERIFY(!events.at(2).previousStorePath.isEmpty());
        QCOMPARE(history.projectEvents(project.path(), 1).size(), 1);
        QVERIFY(history.projectEvents(QString(), 100).isEmpty());
    }

    void changeTextsShowBeforeAndAfter() {
        QTemporaryDir store;
        QTemporaryDir project;
        je::LocalHistory history(store.path());
        const QString path = project.filePath("a.py");
        QVERIFY(history.record(path, "one\r\n", {}, kStart));
        QVERIFY(history.record(path, "two\n", {}, kStart.addSecs(1)));
        const auto events = history.projectEvents(project.path(), 10);
        QCOMPARE(events.size(), 1);
        auto future = history.changeTextsAsync(events);
        QTRY_VERIFY(future.isFinished());
        const auto texts = future.result();
        QCOMPARE(texts.size(), 1);
        QVERIFY(texts.first().valid && texts.first().hasBefore);
        QCOMPARE(texts.first().before, QStringLiteral("one\n"));
        QCOMPARE(texts.first().after, QStringLiteral("two\n"));
        QCOMPARE(texts.first().filePath, path);
        auto grouped = history.recentChangesAsync(project.path());
        QTRY_VERIFY(grouped.isFinished());
        QCOMPARE(grouped.result().size(), 1);
    }

    void groupingJoinsNearbySavesOfDifferentFiles() {
        // 相隔不超過間距的存檔連成一組；間距以組裡最舊的一筆計 / Saves chain into one set while each gap is small.
        const auto sets = je::groupHistoryEvents({change("a", 0), change("b", 2000), change("c", 4500), change("d", 20000)},
                                                 3000, 10);
        QCOMPARE(sets.size(), 2);
        QCOMPARE(files(sets.at(0)), (QStringList{"d"}));
        QCOMPARE(files(sets.at(1)), (QStringList{"c", "b", "a"}));
        QCOMPARE(sets.at(0).time, kStart.addMSecs(20000));
        QCOMPARE(sets.at(1).time, kStart.addMSecs(4500));
    }

    void groupingSplitsLabelsAndRepeatedFiles() {
        const auto sets = je::groupHistoryEvents(
            {change("a", 0), change("a", 1000), change("b", 1500), change("c", 2000, QStringLiteral("Label")), change("d", 2500)},
            3000, 10);
        QCOMPARE(sets.size(), 4);
        QCOMPARE(files(sets.at(0)), (QStringList{"d"}));
        QCOMPARE(sets.at(1).label, QStringLiteral("Label"));
        QCOMPARE(files(sets.at(1)), (QStringList{"c"}));
        QCOMPARE(files(sets.at(2)), (QStringList{"b", "a"}));
        QCOMPARE(files(sets.at(3)), (QStringList{"a"}));
    }

    void groupingStopsAtTheSetLimit() {
        QList<je::HistoryEvent> events;
        for (int i = 0; i < 10; ++i) {
            events.append(change(QString::number(i), i * 10000));
        }
        const auto sets = je::groupHistoryEvents(events, 3000, 3);
        QCOMPARE(sets.size(), 3);
        QCOMPARE(files(sets.first()), (QStringList{"9"}));
        QCOMPARE(files(sets.last()), (QStringList{"7"}));
        QVERIFY(je::groupHistoryEvents({}, 3000, 3).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestRecentChanges)
#include "test_recent_changes.moc"
