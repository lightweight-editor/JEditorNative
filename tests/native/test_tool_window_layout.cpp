// 工具視窗的排列：預設位置、使用者的調整，以及只存差異 / Tool window placement: the defaults, the user's changes, and saving only the differences.

#include "core/ToolWindowLayout.h"

#include <QtTest>

using je::ToolSide;
using je::ToolWindowLayout;

class TestToolWindowLayout : public QObject {
    Q_OBJECT

private slots:
    void defaultsFollowTheEverydayWorkflow() {
        const ToolWindowLayout layout;
        QCOMPARE(layout.side("project"), ToolSide::Left);
        QCOMPARE(layout.side("terminal"), ToolSide::Bottom);
        QCOMPARE(layout.side("assistant"), ToolSide::Right);
        QVERIFY(layout.isPinned("project") && layout.isPinned("terminal") && layout.isPinned("assistant"));
        QVERIFY(!layout.isPinned("log") && !layout.isPinned("bookmarks"));
        QVERIFY(layout.order("project") < layout.order("commit"));
        QVERIFY(layout.order("run") < layout.order("debug"));
        QVERIFY(layout.save().isEmpty());
    }

    void unknownToolWindowsGoLastAtTheBottom() {
        const ToolWindowLayout layout;
        QCOMPARE(layout.side("fromAPlugin"), ToolSide::Bottom);
        QVERIFY(!layout.isPinned("fromAPlugin"));
        QVERIFY(layout.order("fromAPlugin") > layout.order("dataView"));
    }

    void changesSurviveSavingAndLoading() {
        ToolWindowLayout layout;
        layout.setSide("assistant", ToolSide::Bottom);
        layout.setPinned("log", true);
        layout.setPinned("tests", false);
        QCOMPARE(layout.save().size(), 3);
        const ToolWindowLayout loaded(layout.save());
        QCOMPARE(loaded.side("assistant"), ToolSide::Bottom);
        QVERIFY(loaded.isPinned("assistant"));
        QVERIFY(loaded.isPinned("log"));
        QCOMPARE(loaded.side("log"), ToolSide::Bottom);
        QVERIFY(!loaded.isPinned("tests"));
        QCOMPARE(loaded.save(), layout.save());
    }

    void changingBackLeavesNothingToSave() {
        ToolWindowLayout layout;
        layout.setSide("assistant", ToolSide::Bottom);
        layout.setPinned("assistant", false);
        layout.setSide("assistant", ToolSide::Right);
        layout.setPinned("assistant", true);
        QVERIFY(layout.save().isEmpty());
    }

    void leftToolWindowsStayOnTheLeft() {
        ToolWindowLayout layout;
        layout.setSide("project", ToolSide::Right);
        QCOMPARE(layout.side("project"), ToolSide::Left);
        layout.setSide("terminal", ToolSide::Left);
        QCOMPARE(layout.side("terminal"), ToolSide::Bottom);
        layout.setPinned("commit", false);
        const ToolWindowLayout loaded(layout.save());
        QCOMPARE(loaded.side("commit"), ToolSide::Left);
        QVERIFY(!loaded.isPinned("commit"));
    }

    void damagedSettingsAreIgnored() {
        const ToolWindowLayout layout({"", "terminal", ":right:pinned", "a:b:c:d", "terminal:nowhere:nonsense"});
        QCOMPARE(layout.side("terminal"), ToolSide::Bottom);
        QVERIFY(!layout.isPinned("terminal"));
        QCOMPARE(layout.side("project"), ToolSide::Left);
    }
};

QTEST_GUILESS_MAIN(TestToolWindowLayout)
#include "test_tool_window_layout.moc"
