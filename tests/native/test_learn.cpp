#include "core/Lessons.h"
#include "core/Settings.h"
#include "ui/LearnPanel.h"
#include "ui/MainWindow.h"
#include "ui/SettingsDialog.h"

#include <QAction>
#include <QFile>
#include <QKeySequence>
#include <QPushButton>
#include <QSet>
#include <QSignalSpy>
#include <QtTest>

namespace {

QAction* actionWith(QObject* owner, const QString& keys) {
    auto* action = new QAction(keys, owner);
    action->setProperty(je::kDefaultShortcutsProperty,
                        QVariant::fromValue(QList<QKeySequence>{QKeySequence(keys, QKeySequence::PortableText)}));
    return action;
}

}  // namespace

class TestLearn : public QObject {
    Q_OBJECT

private slots:
    void everyLessonStepIsBoundInTheRealWindow() {
        je::MainWindow window;
        QSet<QString> bound;
        for (auto* action : window.findChildren<QAction*>()) {
            for (const auto& keys : action->property(je::kDefaultShortcutsProperty).value<QList<QKeySequence>>()) {
                bound.insert(keys.toString(QKeySequence::PortableText));
            }
        }
        QSet<QString> ids;
        const auto lessons = je::builtInLessons();
        QVERIFY(lessons.size() >= 5);
        for (const auto& lesson : lessons) {
            QVERIFY2(!ids.contains(lesson.id), lesson.id);
            ids.insert(lesson.id);
            QVERIFY(!lesson.steps.isEmpty());
            for (const auto& step : lesson.steps) {
                QVERIFY2(bound.contains(QString::fromLatin1(step.shortcut)), step.shortcut);
            }
        }
        QCOMPARE(je::knownLessonIds({"editing", "gone", "navigation"}), QStringList({"navigation", "editing"}));
    }

    void stepsAdvanceOnlyOnTheirActionAndCompletionIsKept() {
        je::openSettings()->remove("learn/completed");
        QObject owner;
        QList<QAction*> actions;
        // 課程清單要先存起來：first() 傳回參考，暫存的清單不會延長壽命，迴圈會讀到已釋放的記憶體
        // Keep the lesson list: first() returns a reference, so a temporary list would not outlive the loop
        // and the loop would read freed memory.
        const QList<je::Lesson> lessons = je::builtInLessons();
        for (const auto& step : lessons.first().steps) {
            actions.append(actionWith(&owner, QString::fromLatin1(step.shortcut)));
        }
        auto* unrelated = actionWith(&owner, "Ctrl+Alt+Shift+F11");
        actions.last()->setShortcut(QKeySequence("Ctrl+Alt+9"));
        je::LearnPanel panel;
        QSignalSpy messages(&panel, &je::LearnPanel::message);
        panel.watch(actions + QList<QAction*>{unrelated});
        actions.at(1)->trigger();
        unrelated->trigger();
        QCOMPARE(panel.currentStep(), 0);
        for (auto* action : std::as_const(actions)) {
            action->trigger();
        }
        QCOMPARE(panel.currentStep(), static_cast<int>(actions.size()));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(je::openSettings()->value("learn/completed").toStringList(), QStringList{"navigation"});
        QSignalSpy practice(&panel, &je::LearnPanel::practiceReady);
        for (auto* button : panel.findChildren<QPushButton*>()) {
            if (button->text() == "Open Practice File") {
                button->click();
            }
        }
        QTRY_COMPARE(practice.size(), 1);
        QFile file(practice.first().first().toString());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray(lessons.first().sample));
    }
};

QTEST_MAIN(TestLearn)
#include "test_learn.moc"
