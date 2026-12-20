#include "core/BreakpointStore.h"
#include "core/InlineDebugValues.h"
#include "core/Settings.h"
#include "ui/DebugPanel.h"

#include <QAction>
#include <QSignalSpy>
#include <QtTest>

using je::inline_debug::InlineValue;
using je::inline_debug::InlineValueHistory;

class TestInlineDebugValues : public QObject {
    Q_OBJECT

private slots:
    void listsTheNamesOfTheEnclosingFunctionUpToTheStop() {
        const QStringList lines{
            "import os",
            "x = 1",
            "",
            "def f(a, b=2):",
            "    \"\"\"Doc with x and a.\"\"\"",
            "    total = a + b  # x in a comment",
            "    name = \"x and total\"",
            "    print(total, name.upper(), key=a)",
            "    def inner(a):",
            "        return a + x",
            "    result = total.real + os.sep",
        };
        const QMap<int, QStringList> names = je::inline_debug::namesByLine(lines, 0);
        QCOMPARE(names.keys(), QList<int>({3, 5, 6, 7, 10}));
        QCOMPARE(names.value(3), QStringList({"a", "b"}));
        QCOMPARE(names.value(5), QStringList({"total", "a", "b"}));
        QCOMPARE(names.value(6), QStringList({"name"}));
        QCOMPARE(names.value(7), QStringList({"print", "total", "name", "a"}));
        QCOMPARE(names.value(10), QStringList({"result", "total", "os"}));
    }

    void moduleFramesSkipFunctionBodies() {
        const QStringList lines{"a = 1", "def g(a):", "    return a", "b = a + 1"};
        const QMap<int, QStringList> names = je::inline_debug::namesByLine(lines, 20);
        QCOMPARE(names.keys(), QList<int>({20, 23}));
        QCOMPARE(names.value(20), QStringList({"a"}));
        QCOMPARE(names.value(23), QStringList({"b", "a"}));
    }

    void stringsSpanningLinesDoNotEndTheFunction() {
        const QStringList lines{"def h():", "    text = \"\"\"", "not code", "\"\"\"", "    y = text"};
        const QMap<int, QStringList> names = je::inline_debug::namesByLine(lines, 0);
        QCOMPARE(names.keys(), QList<int>({1, 4}));
        QCOMPARE(names.value(4), QStringList({"y", "text"}));
    }

    void continuationLinesBelongToTheirStatement() {
        const QStringList lines{"class C:", "    def f(self, n):", "        value = compute(", "            n,",
                                "            flag=True)"};
        const QMap<int, QStringList> names = je::inline_debug::namesByLine(lines, 0);
        QCOMPARE(names.keys(), QList<int>({1, 2, 3}));
        QCOMPARE(names.value(1), QStringList({"self", "n"}));
        QCOMPARE(names.value(2), QStringList({"value", "compute"}));
        QCOMPARE(names.value(3), QStringList({"n"}));
    }

    void stringPrefixesAreNotNames() {
        const QStringList lines{"s = f\"{secret}\" + rb'x' + name + 1.5e3"};
        QCOMPARE(je::inline_debug::namesByLine(lines, 0).value(0), QStringList({"s", "name"}));
    }

    void clipsLongValuesOnOneLine() {
        QCOMPARE(je::inline_debug::clipValue("a\nb\r\nc"), QString("a b  c"));
        const QString exact(je::inline_debug::kMaxValueChars, u'x');
        QCOMPARE(je::inline_debug::clipValue(exact), exact);
        const QString clipped = je::inline_debug::clipValue(exact + QChar(u'y'));
        QCOMPARE(clipped.size(), qsizetype(je::inline_debug::kMaxValueChars));
        QVERIFY(clipped.endsWith(QChar(0x2026)));
        QCOMPARE(je::inline_debug::clipValue("abcdef", 4), QString("abc") + QChar(0x2026));
    }

    void buildsLineValuesFromTheFrame() {
        const QMap<int, QStringList> names{{3, {"a", "b", "missing"}}, {4, {"missing"}}};
        const QHash<QString, QString> values{{"a", "1"}, {"b", "'x'"}};
        const QMap<int, QList<InlineValue>> lines = je::inline_debug::inlineValues(names, values, {"b"});
        QCOMPARE(lines.keys(), QList<int>({3}));
        QCOMPARE(je::inline_debug::inlineText(lines.value(3)), QString("a: 1, b: 'x'"));
        QVERIFY(!lines.value(3).at(0).changed);
        QVERIFY(lines.value(3).at(1).changed);
    }

    void tracksValuesChangedSinceThePreviousStop() {
        InlineValueHistory history;
        QVERIFY(history.record("f", {{"a", "1"}}).isEmpty());
        history.advance();
        QCOMPARE(history.record("f", {{"a", "1"}, {"b", "2"}}), QSet<QString>({"b"}));
        // 同一次停留再看一次（換框架又換回來）結果一樣 / Looking again at the same stop gives the same answer.
        QCOMPARE(history.record("f", {{"a", "1"}, {"b", "2"}}), QSet<QString>({"b"}));
        QVERIFY(history.record("g", {{"a", "5"}}).isEmpty());
        history.advance();
        QCOMPARE(history.record("f", {{"a", "3"}, {"b", "2"}}), QSet<QString>({"a"}));
        history.clear();
        QVERIFY(history.record("f", {{"a", "4"}}).isEmpty());
    }

    void thePanelMenuAndTheSettingShareOneSwitch() {
        je::openSettings()->remove(je::inline_debug::kShowValuesInlineKey);
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* action = panel.findChild<QAction*>("showValuesInline");
        QVERIFY(action && action->isChecked() && panel.showValuesInline());
        QSignalSpy changes(&panel, &je::DebugPanel::showValuesInlineChanged);
        action->trigger();
        QCOMPARE(changes.size(), 1);
        QVERIFY(!je::openSettings()->value(je::inline_debug::kShowValuesInlineKey, true).toBool());
        // 設定對話框改回來：重新讀取時勾選並通知 / The Settings dialog turns it back on: a reload checks and notifies.
        je::openSettings()->setValue(je::inline_debug::kShowValuesInlineKey, true);
        panel.reloadSettings();
        QCOMPARE(changes.size(), 2);
        QVERIFY(panel.showValuesInline());
        panel.reloadSettings();
        QCOMPARE(changes.size(), 2);
    }
};

QTEST_MAIN(TestInlineDebugValues)
#include "test_inline_debug_values.moc"
