// Notifications：同群組同標題在十秒內合併、記錄有上限、各群組的顯示方式與未讀數；泡泡最多三個、不搶焦點、
// 放在狀態列上方，簡報與禪模式不跳；鈴鐺顯示未讀數，打開工具視窗就算讀過。
// Notifications: the same group and title within ten seconds merge, the log is capped, each group's display and
// the unread count; at most three balloons that never take focus, above the status bar, none in quiet modes; the
// bell shows the unread count and opening the tool window marks everything read.

#include "core/Notifications.h"
#include "ui/NotificationCenter.h"
#include "ui/NotificationsPanel.h"

#include <QMainWindow>
#include <QStatusBar>
#include <QtTest>

namespace {

using je::Notification;
using je::NotificationDisplay;
using je::NotificationType;

QDateTime start() {
    return QDateTime(QDate(2026, 12, 20), QTime(10, 0));
}

Notification note(const QString& group, const QString& title, NotificationType type = NotificationType::Information) {
    Notification notification;
    notification.group = group;
    notification.type = type;
    notification.title = title;
    notification.content = title + QStringLiteral(" details");
    return notification;
}

/// 每個測試用自己的群組並明確設定顯示方式，不受上一次執行存下的設定影響
/// Each test uses its own group with an explicit display, so settings saved by an earlier run never matter.
QString balloonGroup(const QString& name) {
    je::NotificationCenter::policies().setDisplay(name, NotificationDisplay::Balloon);
    return name;
}

}  // namespace

class TestNotifications : public QObject {
    Q_OBJECT

private slots:
    void coalescesTheSameGroupAndTitleWithinTenSeconds() {
        je::NotificationLog log;
        const auto first = log.add(note("Git", "Push failed"), NotificationDisplay::Balloon, start());
        QVERIFY(!first.coalesced);
        auto repeat = note("Git", "Push failed", NotificationType::Error);
        repeat.content = QStringLiteral("rejected");
        const auto second = log.add(repeat, NotificationDisplay::Balloon, start().addSecs(5));
        QVERIFY(second.coalesced);
        QCOMPARE(second.id, first.id);
        QCOMPARE(log.entries().size(), 1);
        QCOMPARE(log.entries().first().count, 2);
        QCOMPARE(log.entries().first().content, QString("rejected"));
        QCOMPARE(log.entries().first().type, NotificationType::Error);

        // 合併以最後一次為準往後算；超過十秒就是新的一則 / Merging counts from the latest repeat; past ten seconds it is new.
        QVERIFY(log.add(note("Git", "Push failed"), NotificationDisplay::Balloon, start().addSecs(14)).coalesced);
        QVERIFY(!log.add(note("Git", "Push failed"), NotificationDisplay::Balloon, start().addSecs(30)).coalesced);
        QVERIFY(!log.add(note("Git", "Fetch failed"), NotificationDisplay::Balloon, start().addSecs(31)).coalesced);
        QVERIFY(!log.add(note("Other", "Fetch failed"), NotificationDisplay::Balloon, start().addSecs(32)).coalesced);
        QCOMPARE(log.entries().size(), 4);
        QCOMPARE(log.entries().last().count, 3);
    }

    void keepsTheNewestUpToTheCapacity() {
        je::NotificationLog log(3);
        for (int i = 0; i < 5; ++i) {
            log.add(note("Group", QStringLiteral("Title %1").arg(i)), NotificationDisplay::Balloon, start().addSecs(i));
        }
        QCOMPARE(log.entries().size(), 3);
        QCOMPARE(log.entries().first().title, QString("Title 4"));
        QCOMPARE(log.entries().last().title, QString("Title 2"));
    }

    void displayDecidesBalloonsAndUnreadCounts() {
        je::NotificationLog log;
        QVERIFY(log.add(note("A", "balloon"), NotificationDisplay::Balloon, start()).balloon);
        QVERIFY(!log.add(note("B", "tool window"), NotificationDisplay::ToolWindowOnly, start()).balloon);
        const auto silent = log.add(note("C", "silent"), NotificationDisplay::NoPopup, start());
        QVERIFY(!silent.balloon);
        QVERIFY(log.find(silent.id)->read);
        QCOMPARE(log.unreadCount(), 2);

        QVERIFY(log.markRead(log.entries().last().id));
        QVERIFY(!log.markRead(log.entries().last().id));
        QCOMPARE(log.unreadCount(), 1);
        QVERIFY(log.markAllRead());
        QVERIFY(!log.markAllRead());
        QCOMPARE(log.unreadCount(), 0);

        // 已讀的又發生一次就再算未讀 / A read entry that happens again is unread again.
        log.add(note("A", "balloon"), NotificationDisplay::Balloon, start().addSecs(1));
        QCOMPARE(log.unreadCount(), 1);
        QVERIFY(log.remove(silent.id));
        QVERIFY(log.find(silent.id) == nullptr);
    }

    void warningsAndErrorsStickByDefault() {
        QVERIFY(!je::resolveSticky(note("G", "t")));
        QVERIFY(je::resolveSticky(note("G", "t", NotificationType::Warning)));
        QVERIFY(je::resolveSticky(note("G", "t", NotificationType::Error)));
        auto transient = note("G", "t", NotificationType::Error);
        transient.sticky = false;
        QVERIFY(!je::resolveSticky(transient));
    }

    void policiesRegisterGroupsAndRoundTrip() {
        je::NotificationPolicies policies;
        QVERIFY(policies.registerGroup("Git"));
        QVERIFY(!policies.registerGroup("Git"));
        QVERIFY(!policies.registerGroup(QString()));
        QCOMPARE(policies.display("Git"), NotificationDisplay::Balloon);
        QCOMPARE(policies.display("Unknown"), NotificationDisplay::Balloon);
        policies.setDisplay("Language Servers", NotificationDisplay::ToolWindowOnly);
        policies.setDisplay("Settings Sync", NotificationDisplay::NoPopup);
        QCOMPARE(policies.groups(), QStringList({"Git", "Language Servers", "Settings Sync"}));

        const auto restored = je::NotificationPolicies::decode(policies.encode() + QStringList{"future\tNew Group", "broken"});
        QCOMPARE(restored.display("Language Servers"), NotificationDisplay::ToolWindowOnly);
        QCOMPARE(restored.display("Settings Sync"), NotificationDisplay::NoPopup);
        QCOMPARE(restored.groups(), QStringList({"Git", "Language Servers", "New Group", "Settings Sync"}));
        QCOMPARE(restored.display("New Group"), NotificationDisplay::Balloon);
    }

    void splitsTodayFromEarlier() {
        const QDate today = start().date();
        QCOMPARE(je::notificationSection(start(), today), je::NotificationSection::Today);
        QCOMPARE(je::notificationSection(start().addDays(-1), today), je::NotificationSection::Earlier);
    }

    void stacksAtMostThreeBalloonsAboveTheStatusBar() {
        QMainWindow window;
        window.statusBar()->showMessage(QStringLiteral("ready"));
        auto* center = new je::NotificationCenter(&window);
        window.resize(900, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QString group = balloonGroup("Test Balloons");
        for (int i = 0; i < 5; ++i) {
            center->post(note(group, QStringLiteral("Balloon %1").arg(i), NotificationType::Error));
        }
        const QList<je::NotificationBalloon*> balloons = center->balloons();
        QCOMPARE(balloons.size(), je::NotificationCenter::kMaxBalloons);
        QCOMPARE(center->log().entries().size(), 5);
        QCOMPARE(center->unreadCount(), 5);
        const int statusTop = window.statusBar()->geometry().top();
        for (je::NotificationBalloon* balloon : balloons) {
            QVERIFY(balloon->testAttribute(Qt::WA_ShowWithoutActivating));
            QCOMPARE(balloon->focusPolicy(), Qt::NoFocus);
            QVERIFY(balloon->geometry().bottom() < statusTop);
            QVERIFY(balloon->geometry().right() < window.width());
        }
        // 最新的在最下面 / The newest is at the bottom.
        QVERIFY(balloons.last()->geometry().top() > balloons.first()->geometry().bottom());

        // 合併的通知更新原本的泡泡，不多開一個 / A merged notification updates its balloon instead of adding one.
        center->post(note(group, QStringLiteral("Balloon 4"), NotificationType::Error));
        QCOMPARE(center->balloons().size(), je::NotificationCenter::kMaxBalloons);
        QCOMPARE(center->log().entries().first().count, 2);
    }

    void quietModesAndOtherDisplaysShowNoBalloon() {
        QMainWindow window;
        auto* center = new je::NotificationCenter(&window);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        center->setQuiet(true);
        center->post(note(balloonGroup("Test Quiet"), "quiet"));
        QVERIFY(center->balloons().isEmpty());
        QCOMPARE(center->unreadCount(), 1);
        center->setQuiet(false);

        je::NotificationCenter::policies().setDisplay("Test Tool Window", NotificationDisplay::ToolWindowOnly);
        center->post(note("Test Tool Window", "listed"));
        QVERIFY(center->balloons().isEmpty());
        QCOMPARE(center->unreadCount(), 2);
        je::NotificationCenter::policies().setDisplay("Test Silent", NotificationDisplay::NoPopup);
        center->post(note("Test Silent", "silent"));
        QVERIFY(center->balloons().isEmpty());
        QCOMPARE(center->unreadCount(), 2);
        QCOMPARE(center->log().entries().size(), 3);
    }

    void actionsRunAndMarkTheNotificationRead() {
        QMainWindow window;
        auto* center = new je::NotificationCenter(&window);
        window.show();
        int runs = 0;
        auto notification = note(balloonGroup("Test Actions"), "with action", NotificationType::Warning);
        notification.actions = {{QStringLiteral("Restart"), [&runs] { ++runs; }}};
        const quint64 id = center->post(notification);
        QCOMPARE(center->balloons().size(), 1);
        center->runAction(id, 0);
        center->runAction(id, 5);
        QCOMPARE(runs, 1);
        QVERIFY(center->log().find(id)->read);
        QVERIFY(center->balloons().isEmpty());
    }

    void findsTheCentreOfTheContainingWindow() {
        QMainWindow window;
        auto* center = new je::NotificationCenter(&window);
        auto* panel = new QWidget(&window);
        QObject helper(panel);
        QCOMPARE(je::NotificationCenter::of(&helper), center);
        QCOMPARE(je::NotificationCenter::of(&window), center);
        QObject orphan;
        QVERIFY(je::NotificationCenter::of(&orphan) == nullptr);
        QVERIFY(!je::NotificationCenter::post(&orphan, note("Test", "nowhere")));
        QVERIFY(je::NotificationCenter::post(&helper, note(balloonGroup("Test Lookup"), "found")));
        QCOMPARE(center->log().entries().size(), 1);
    }

    void bellCountsUnreadAndTheToolWindowMarksThemRead() {
        QMainWindow window;
        auto* center = new je::NotificationCenter(&window);
        je::NotificationBell bell(center);
        QVERIFY(bell.text().isEmpty());
        center->setQuiet(true);
        center->post(note(balloonGroup("Test Bell"), "one"));
        center->post(note("Test Bell", "two"));
        QCOMPARE(bell.text(), QString("2"));

        je::NotificationsPanel panel(center);
        panel.show();
        QCOMPARE(center->unreadCount(), 0);
        QVERIFY(bell.text().isEmpty());
        center->clear();
        QVERIFY(center->log().entries().isEmpty());
    }
};

QTEST_MAIN(TestNotifications)
#include "test_notifications.moc"
