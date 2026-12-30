#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr auto kTitle = "Tasks and Time Tracking";

QAction* named(QObject* parent, const QString& text) {
    for (auto* action : parent->findChildren<QAction*>()) {
        if (action->text().remove(u'&') == text || action->objectName() == text) {
            return action;
        }
    }
    return nullptr;
}

bool save(const QString& path) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("first\nsecond line\n") > 0 && file.commit();
}

QWidget* tasks(je::MainWindow& window) {
    auto* action = named(&window, kTitle);
    if (!action) {
        return nullptr;
    }
    action->trigger();
    return window.findChild<QWidget*>("tasksPanel");
}

void submit(QDialog* dialog) {
    QVERIFY(dialog && !dialog->isModal());
    auto* buttons = dialog->findChild<QDialogButtonBox*>();
    QVERIFY(buttons);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    QVERIFY(ok && ok->isEnabled());
    ok->click();
}

void add(QWidget* panel, const QString& name) {
    auto* action = named(panel, "newTask");
    QVERIFY(action);
    QTRY_VERIFY(action->isEnabled());
    action->trigger();
    auto* dialog = panel->findChild<QDialog*>("taskEditor");
    QVERIFY(dialog);
    auto* title = dialog->findChild<QLineEdit*>("taskTitle");
    QVERIFY(title);
    title->setText(name);
    submit(dialog);
    QTRY_VERIFY(action->isEnabled());
}

}  // namespace

class TestTasksPanel : public QObject {
    Q_OBJECT

private:
    const QString original_ = QDir::currentPath();
    QTemporaryDir config_;
    QTemporaryDir first_;
    QTemporaryDir second_;

private slots:
    void initTestCase() {
        QVERIFY(first_.isValid() && second_.isValid() && config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void cleanup() {
        QVERIFY(QDir::setCurrent(original_));
    }

    void projectAndLiftedTabsReuseTheSamePanel() {
        je::MainWindow window;
        QVERIFY(!window.findChild<QWidget*>("tasksPanel"));
        auto* panel = tasks(window);
        QVERIFY(panel);
        auto* create = named(panel, "newTask");
        QVERIFY(create && !create->isEnabled());
        window.openProject(first_.path());
        QTRY_VERIFY(create->isEnabled());
        auto* lift = named(&window, "Open as Editor Tab");
        QVERIFY(lift);
        lift->trigger();
        QCOMPARE(tasks(window), panel);
        QCOMPARE(window.findChildren<QWidget*>("tasksPanel").size(), 1);
        QVERIFY(panel->minimumSizeHint().width() < 480);
        create->trigger();
        QPointer<QDialog> open = panel->findChild<QDialog*>("taskEditor");
        QVERIFY(open);
        window.openProject(second_.path());
        QTRY_VERIFY(!open || !open->isVisible());
        QTRY_VERIFY(create->isEnabled());
    }

    void captureEditFilterAndRestoreAfterSwitchingProject() {
        const auto file = first_.filePath("context.txt");
        QVERIFY(save(file));
        je::MainWindow window;
        window.openProject(first_.path());
        auto* editor = window.openFile(file);
        QVERIFY(editor);
        editor->goTo({1, 4});
        auto* panel = tasks(window);
        QVERIFY(panel);
        auto* tree = panel->findChild<QTreeWidget*>("taskList");
        auto* filter = panel->findChild<QLineEdit*>("taskFilter");
        auto* status = panel->findChild<QComboBox*>("statusFilter");
        QVERIFY(tree && filter && status);
        add(panel, "Context");
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        auto* edit = named(panel, "editTask");
        QVERIFY(edit && edit->isEnabled());
        edit->trigger();
        auto* dialog = panel->findChild<QDialog*>("taskEditor");
        QVERIFY(dialog);
        dialog->findChild<QLineEdit*>("taskTitle")->setText("New title");
        dialog->findChild<QComboBox*>("taskStatus")->setCurrentIndex(2);
        submit(dialog);
        QTRY_COMPARE(tree->topLevelItem(0)->text(0), "New title");
        status->setCurrentIndex(1);
        QVERIFY(tree->topLevelItem(0)->isHidden());
        status->setCurrentIndex(0);
        filter->setText("unused");
        QVERIFY(tree->topLevelItem(0)->isHidden());
        filter->setText("new");
        QVERIFY(!tree->topLevelItem(0)->isHidden());
        window.openProject(second_.path());
        QTRY_VERIFY(named(panel, "newTask")->isEnabled());
        QCOMPARE(tree->topLevelItemCount(), 0);
        window.openProject(first_.path());
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        auto* restore = named(panel, "restoreTaskLocation");
        QVERIFY(restore && restore->isEnabled());
        restore->trigger();
        const auto restored = [&] {
            for (auto* open : window.findChildren<je::CodeEditor*>()) {
                if (open->filePath() == file && open->textCursor().blockNumber() == 1
                    && open->textCursor().positionInBlock() == 4) {
                    return true;
                }
            }
            return false;
        };
        QTRY_VERIFY(restored());
    }

    void manualEntryAndTimerSurviveCloseWithoutChargingDowntime() {
        {
            je::MainWindow window;
            window.openProject(second_.path());
            auto* panel = tasks(window);
            QVERIFY(panel);
            add(panel, "Manual and timer");
            auto* manual = named(panel, "addTaskTime");
            auto* start = named(panel, "toggleTaskTimer");
            auto* entries = panel->findChild<QTableView*>("timeEntries");
            QVERIFY(manual && start && entries);
            manual->trigger();
            auto* dialog = panel->findChild<QDialog*>("timeEditor");
            QVERIFY(dialog);
            dialog->findChild<QSpinBox*>()->setValue(45);
            submit(dialog);
            QTRY_COMPARE(entries->model()->rowCount(), 1);
            auto* total = panel->findChild<QLabel*>("taskTotal");
            QVERIFY(total && total->text().contains("00:45:00"));
            start->trigger();
            QTRY_VERIFY(start->text().contains("Pause"));
            QTest::qWait(1200);
            QTRY_VERIFY(total->text().contains("00:45:01"));
        }
        je::MainWindow reopened;
        reopened.openProject(second_.path());
        auto* panel = tasks(reopened);
        QVERIFY(panel);
        auto* entries = panel->findChild<QTableView*>("timeEntries");
        QTRY_COMPARE(entries->model()->rowCount(), 2);
        auto* total = panel->findChild<QLabel*>("taskTotal");
        auto* start = named(panel, "toggleTaskTimer");
        QVERIFY(!start->text().contains("Pause"));
        const auto stopped = total->text();
        QTest::qWait(1200);
        QCOMPARE(total->text(), stopped);
    }

    void startingAnotherTaskPausesThePreviousTimer() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        je::MainWindow window;
        window.openProject(dir.path());
        auto* panel = tasks(window);
        QVERIFY(panel);
        add(panel, "A");
        auto* toggle = named(panel, "toggleTaskTimer");
        auto* tree = panel->findChild<QTreeWidget*>("taskList");
        QVERIFY(toggle && tree);
        toggle->trigger();
        QTRY_VERIFY(toggle->text().contains("Pause"));
        add(panel, "B");
        QCOMPARE(tree->currentItem()->text(0), "B");
        toggle->trigger();
        QTRY_VERIFY(toggle->isEnabled() && toggle->text().contains("Pause"));
        const auto first = tree->topLevelItem(0)->text(2);
        QTest::qWait(1200);
        QCOMPARE(tree->topLevelItem(0)->text(2), first);
        QVERIFY(tree->topLevelItem(1)->text(2) != "00:00:00");
        toggle->trigger();
        QTRY_VERIFY(toggle->isEnabled() && !toggle->text().contains("Pause"));
        QVERIFY(QDir::setCurrent(original_));
    }
};

QTEST_MAIN(TestTasksPanel)
#include "test_tasks_panel.moc"
