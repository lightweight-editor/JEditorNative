// 中斷點：跟著編輯移動、設定檔編碼，以及 store 的切換。
// Breakpoints: following edits, the settings encoding, and toggling in the store.
#include "core/BreakpointStore.h"

#include <QSignalSpy>
#include <QtTest>

class TestBreakpoints : public QObject {
    Q_OBJECT

private slots:
    void linesBeforeAnEditStay() {
        const je::LineEdit edit{10, 4, 10, 12, true};
        QCOMPARE(je::shiftBreakpointLines({2, 9}, edit), (QList<int>{2, 9}));
    }

    void linesAfterAnInsertionMoveDown() {
        // 在第 5 行中間插入兩行 / Two lines inserted in the middle of line 5.
        const je::LineEdit edit{5, 3, 5, 7, true};
        QCOMPARE(je::shiftBreakpointLines({5, 6, 20}, edit), (QList<int>{5, 8, 22}));
    }

    void enterAtLineStartPushesTheBreakpoint() {
        const je::LineEdit edit{5, 0, 5, 6, true};
        QCOMPARE(je::shiftBreakpointLines({5}, edit), (QList<int>{6}));
    }

    void deletedLinesLoseTheirBreakpoints() {
        // 刪掉第 3 行中間到第 6 行中間 / Deleting from mid line 3 to mid line 6.
        const je::LineEdit edit{3, 2, 6, 3, false};
        QCOMPARE(je::shiftBreakpointLines({1, 3, 4, 6, 7, 10}, edit), (QList<int>{1, 3, 4, 7}));
    }

    void encodingRoundTrips() {
        const QHash<QString, QList<int>> byPath{{"C:/p/a.py", {0, 4, 12}}, {"C:/p/b c.py", {7}}};
        const QStringList entries = je::encodeBreakpoints(byPath);
        QCOMPARE(entries.size(), 2);
        QCOMPARE(je::decodeBreakpoints(entries), byPath);
        QVERIFY(je::decodeBreakpoints({"garbage", "x,y\tC:/p/a.py", "\tC:/p/a.py"}).isEmpty());
    }

    void storeTogglesAndSignals() {
        je::BreakpointStore store;
        QSignalSpy changed(&store, &je::BreakpointStore::changed);
        store.toggle("C:/p/a.py", 3);
        store.toggle("C:/p/a.py", 1);
        QCOMPARE(store.lines("C:/p/a.py"), (QList<int>{1, 3}));
        QVERIFY(store.contains("C:/p/a.py", 3));
        store.toggle("C:/p/a.py", 3);
        QCOMPARE(store.lines("C:/p/a.py"), (QList<int>{1}));
        QCOMPARE(changed.size(), 3);
        store.setLines("C:/p/a.py", {1});
        QCOMPARE(changed.size(), 3);
        store.toggle("C:/p/a.py", 1);
        QVERIFY(store.paths().isEmpty());
    }

    void storeSavesAndLoads() {
        je::BreakpointStore store;
        store.toggle("C:/p/a.py", 2);
        store.toggle("C:/p/b.py", 5);
        je::BreakpointStore other;
        other.load(store.save());
        QCOMPARE(other.lines("C:/p/a.py"), (QList<int>{2}));
        QCOMPARE(other.lines("C:/p/b.py"), (QList<int>{5}));
    }
};

QTEST_GUILESS_MAIN(TestBreakpoints)
#include "test_breakpoints.moc"
