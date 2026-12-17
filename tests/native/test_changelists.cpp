#include "GitFixture.h"
#include "core/GitRepository.h"
#include "ui/CommitPanel.h"

#include <QComboBox>
#include <QAbstractItemModelTester>
#include <QAction>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QtTest>

class TestChangeLists : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
        qputenv("GIT_CONFIG_GLOBAL", settings_.filePath("gitconfig").toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
    }

    void commitPanelShowsLocalLists() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        QTRY_COMPARE_WITH_TIMEOUT(repo.status().files.size(), 2, 10000);
        auto* combo = panel.findChild<QComboBox*>("commitChangelist");
        QVERIFY(combo);
        QTRY_COMPARE(combo->count(), 1);
        QCOMPARE(combo->currentData().toString(), "Default");
        QCOMPARE(temp.git({"diff", "--cached"}), QByteArray{});
    }

    void localAssignmentsSurviveRefreshSwitchesAndShortcuts() {
        TestRepo first;
        TestRepo second;
        first.init();
        second.init();
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(first.dir.path());
        auto* combo = panel.findChild<QComboBox*>("commitChangelist");
        auto* tree = panel.findChild<QTreeView*>("commitChanges");
        auto* button = panel.findChild<QPushButton*>("commitButton");
        auto* directory = panel.findChild<QAction*>("groupDirectory");
        auto* module = panel.findChild<QAction*>("groupModule");
        auto* options = panel.findChild<QToolButton*>("commitOptions");
        QVERIFY(combo && tree && button && directory && module && options);
        QAbstractItemModelTester tester(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        const auto group = tree->model()->index(0, 0);
        QCOMPARE(tree->model()->rowCount(group), 2);
        const auto firstFile = tree->model()->index(0, 0, group);
        QCOMPARE(firstFile.data().toString(), "example.txt");
        QVERIFY(tree->model()->setData(firstFile, Qt::Unchecked, Qt::CheckStateRole));
        tree->setCurrentIndex(firstFile);
        submitText("Fix");
        QTest::keyClick(tree, Qt::Key_M, Qt::AltModifier | Qt::ShiftModifier);
        QTRY_COMPARE_WITH_TIMEOUT(combo->count(), 2, 5000);
        QCOMPARE(combo->currentData().toString(), "Default");
        combo->setCurrentIndex(combo->findData("Fix"));
        QTRY_VERIFY(button->isEnabled());
        QTest::keyClick(tree, Qt::Key_Space, Qt::ControlModifier);
        QVERIFY(combo->currentText().startsWith(QStringLiteral("★")));
        QTest::keyClick(tree, Qt::Key_P, Qt::ControlModifier | Qt::AltModifier);
        QTRY_VERIFY(button->isEnabled());
        QVERIFY(directory->isChecked());
        QTest::keyClick(tree, Qt::Key_M, Qt::ControlModifier | Qt::AltModifier);
        QTRY_VERIFY(button->isEnabled());
        QVERIFY(module->isChecked());
        QTest::keyClick(tree, Qt::Key_O, Qt::ControlModifier);
        QVERIFY(options->menu()->isVisible());
        options->menu()->close();
        submitText("Issue");
        QTest::keyClick(tree, Qt::Key_F2);
        QTRY_VERIFY(button->isEnabled());
        QCOMPARE(combo->currentData().toString(), "Issue");
        QCOMPARE(tree->model()->index(0, 0).data(Qt::CheckStateRole).toInt(), int(Qt::Unchecked));
        QCOMPARE(first.git({"diff", "--cached"}), QByteArray{});
        repo.setProjectRoot(second.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        QCOMPARE(combo->count(), 1);
        repo.setProjectRoot(first.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        QCOMPARE(combo->currentData().toString(), "Issue");
        QCOMPARE(combo->count(), 2);
        QCOMPARE(tree->model()->index(0, 0).data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
        QCOMPARE(first.git({"diff", "--cached"}), QByteArray{});
    }

    void selectedLinesStayLocalUntilExplicitCommit() {
        TestRepo temp;
        temp.init();
        temp.git({"add", "other.txt"});
        const auto staged = temp.git({"diff", "--cached"});
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        auto* combo = panel.findChild<QComboBox*>("commitChangelist");
        auto* button = panel.findChild<QPushButton*>("commitButton");
        auto* message = panel.findChild<QPlainTextEdit*>("commitMessage");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        auto* timer = new QTimer(&panel);
        connect(timer, &QTimer::timeout, &panel, [timer] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "moveChangedLines") {
                return;
            }
            timer->stop();
            auto* rows = dialog->findChild<QListWidget*>("hunkRows");
            auto* target = dialog->findChild<QComboBox*>();
            if (rows && rows->count() == 2 && target && rows->item(0)->checkState() == Qt::Unchecked &&
                rows->item(1)->checkState() == Qt::Checked) {
                target->setEditText("End");
                dialog->accept();
                return;
            }
            dialog->reject();
            QFAIL("Wrong hunk selection");
        });
        timer->start(20);
        panel.moveChangedLines("example.txt", 11, 11);
        QTRY_COMPARE_WITH_TIMEOUT(combo->count(), 2, 10000);
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
        combo->setCurrentIndex(combo->findData("End"));
        QTRY_VERIFY(button->isEnabled());
        message->setPlainText("End only");
        QSignalSpy done(&repo, &je::GitRepository::commandFinished);
        button->click();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 30000);
        QVERIFY2(done.at(0).first().toBool(), qPrintable(done.at(0).at(2).toString()));
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
        QCOMPARE(temp.git({"show", "HEAD:example.txt"}), "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nTEN\n");
        QVERIFY(temp.git({"diff", "--", "example.txt"}).contains("+extra"));
    }

    void pendingCommitCannotConsumeANewerMessage() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        auto* button = panel.findChild<QPushButton*>("commitButton");
        auto* message = panel.findChild<QPlainTextEdit*>("commitMessage");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        std::function<void()> resume;
        panel.setSaveAll([&resume](std::function<void()> callback) {
            resume = std::move(callback);
            return false;
        });
        message->setPlainText("first");
        button->click();
        QVERIFY(resume);
        message->setPlainText("different");
        QSignalSpy messages(&panel, &je::CommitPanel::message);
        resume();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 10000);
        QCOMPARE(temp.git({"log", "-1", "--format=%s"}).trimmed(), "initial");
        QCOMPARE(message->toPlainText(), "different");
    }

private:
    void submitText(const QString& value) {
        QTimer::singleShot(0, this, [value] {
            auto* input = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            QVERIFY(input);
            input->setTextValue(value);
            input->accept();
        });
    }
    QTemporaryDir settings_;
};

QTEST_MAIN(TestChangeLists)
#include "test_changelists.moc"
