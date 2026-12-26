#include "GitFixture.h"
#include "core/GitRepository.h"
#include "ui/CommitPanel.h"
#include "ui/CodeEditor.h"
#include "ui/EditorGit.h"
#include "ui/GitExtras.h"
#include "ui/GitLogPanel.h"
#include <QLineEdit>
#include <QTreeWidget>
#include <QStandardPaths>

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
    /// 倉庫的 hook 擋下提交時，輸出與檔案清單可以交給代理 / When a hook refuses the commit, its output and the files can go to an agent.
    void aRefusedCommitCanGoToAnAgent() {
        TestRepo temp;
        temp.init();
        temp.write(".git/hooks/pre-commit", "#!/bin/sh\nprintf '\\033[31mexample.txt:1: too loud\\033[0m\\n'\necho 'checks failed' >&2\nexit 1\n");
        QVERIFY(QFile::setPermissions(temp.dir.filePath(".git/hooks/pre-commit"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const QByteArray head = temp.git({"rev-parse", "HEAD"});
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        auto* button = panel.findChild<QPushButton*>("commitButton");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        panel.findChild<QPlainTextEdit*>("commitMessage")->setPlainText("Say it louder\n\nMore.");
        QSignalSpy rejected(&panel, &je::CommitPanel::rejected);
        QSignalSpy finished(&repo, &je::GitRepository::commandFinished);
        button->click();
        QTRY_COMPARE_WITH_TIMEOUT(rejected.size(), 1, 10000);
        const QString text = rejected.first().at(1).toString();
        QVERIFY2(text.startsWith("This commit was refused: Say it louder\n\nFiles in it:\n- example.txt\n- other.txt\n\nOutput:\nexample.txt:1: too loud\nchecks failed\n"), qPrintable(text));
        QCOMPARE(finished.size(), 0);
        QCOMPARE(temp.git({"rev-parse", "HEAD"}), head);
        // 修好之後照常提交 / Once fixed, it commits as usual.
        QVERIFY(QFile::remove(temp.dir.filePath(".git/hooks/pre-commit")));
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        button->click();
        QTRY_VERIFY_WITH_TIMEOUT(temp.git({"rev-parse", "HEAD"}) != head, 10000);
        QCOMPARE(rejected.size(), 1);
    }

    void initTestCase() {
        if (QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("git is not on PATH");
        }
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

    void separateDraftsSurviveListRenameAndDelete() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        auto* combo = panel.findChild<QComboBox*>("commitChangelist");
        auto* button = panel.findChild<QPushButton*>("commitButton");
        auto* text = panel.findChild<QPlainTextEdit*>("commitMessage");
        auto* create = panel.findChild<QAction*>("newChangelist");
        auto* remove = panel.findChild<QAction*>("deleteChangelist");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        QVERIFY(create && remove && combo && text);
        text->setPlainText("default draft");
        submitText("Second");
        create->trigger();
        QTRY_VERIFY(button->isEnabled());
        QCOMPARE(combo->currentData().toString(), "Second");
        QVERIFY(text->document()->isEmpty());
        text->setPlainText("second draft");
        submitText("Renamed");
        QTest::keyClick(combo, Qt::Key_F6, Qt::ShiftModifier);
        QTRY_VERIFY(button->isEnabled());
        QCOMPARE(combo->currentData().toString(), "Renamed");
        QCOMPARE(text->toPlainText(), "second draft");
        submitText("Default");
        remove->trigger();
        QTRY_VERIFY(button->isEnabled());
        QCOMPARE(combo->currentData().toString(), "Default");
        QCOMPARE(text->toPlainText(), "default draft\n\nsecond draft");
        QCOMPARE(temp.git({"diff", "--cached"}), QByteArray{});
    }

    void filteredCommitExcludesHiddenCheckedChanges() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        auto* button = panel.findChild<QPushButton*>("commitButton");
        auto* text = panel.findChild<QPlainTextEdit*>("commitMessage");
        auto* filter = panel.findChild<QLineEdit*>("commitPathFilter");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        filter->setText("other");
        QTRY_VERIFY(button->isEnabled());
        text->setPlainText("filtered");
        QSignalSpy done(&repo, &je::GitRepository::commandFinished);
        button->click();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 30000);
        QVERIFY2(done.at(0).first().toBool(), qPrintable(done.at(0).at(2).toString()));
        QCOMPARE(temp.git({"show", "--name-only", "--format=", "HEAD"}).trimmed(), "other.txt");
        QVERIFY(temp.git({"diff", "--", "example.txt"}).contains("+extra"));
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
        QSignalSpy warnings(&panel, &je::CommitPanel::message);
        panel.stageFile("example.txt");
        QCOMPARE(warnings.size(), 1);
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

    void gutterFollowsOnlyTheLatestTextAndProject() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        je::CodeEditor editor;
        QString error;
        QVERIFY2(editor.loadFile(temp.dir.filePath("example.txt"), &error), qPrintable(error));
        je::EditorGit binding(&editor, &repo);
        repo.setProjectRoot(temp.dir.path());
        QTRY_COMPARE_WITH_TIMEOUT(editor.lineChanges().size(), 2, 10000);
        editor.setPlainText(QStringLiteral("temporary\n").repeated(1000));
        QTest::qWait(je::EditorGit::kDiffDelayMs + 1);
        editor.setPlainText("one\ntwo\nthree\nfour\nfive\nSIX\nseven\neight\nnine\nten\n");
        QTRY_VERIFY_WITH_TIMEOUT(editor.lineChanges().size() == 1 && editor.lineChanges().first().line == 5, 10000);
        repo.setProjectRoot({});
        QTRY_VERIFY(editor.lineChanges().isEmpty());
        QTest::qWait(je::EditorGit::kDiffDelayMs + 50);
        QVERIFY(editor.lineChanges().isEmpty());
    }

    void logShortcutShowsAllAffectedFilesAndFiltersWithoutAPathspec() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        QWidget window;
        je::GitExtras extras(&window, &repo, [] { return nullptr; }, {}, {});
        je::GitLogPanel log(&repo, &extras, &window);
        repo.setProjectRoot(temp.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!repo.status().headOid.isEmpty(), 10000);
        window.show();
        log.show();
        auto* list = log.findChild<QTreeWidget*>("gitLogCommits");
        QTRY_VERIFY_WITH_TIMEOUT(list && list->currentItem(), 10000);
        QTest::keyClick(list, Qt::Key_A, Qt::AltModifier | Qt::ShiftModifier);
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QDialog*>("gitAffectedFiles"), 10000);
        auto* dialog = window.findChild<QDialog*>("gitAffectedFiles");
        auto* files = dialog->findChild<QListView*>();
        auto* filter = dialog->findChild<QLineEdit*>();
        QVERIFY(files && filter);
        QCOMPARE(files->model()->rowCount(), 2);
        filter->setText("other");
        QTRY_COMPARE(files->model()->rowCount(), 1);
        QVERIFY(files->model()->index(0, 0).data().toString().endsWith("other.txt"));
        dialog->close();
    }

    void fileHistoryShortcutIncludesSiblings() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        QWidget window;
        je::GitExtras extras(&window, &repo, [] { return nullptr; }, {}, {});
        repo.setProjectRoot(temp.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!repo.status().headOid.isEmpty(), 10000);
        window.show();
        extras.showHistory(temp.dir.filePath("example.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QDialog*>("gitFileHistory"), 10000);
        auto* history = window.findChild<QDialog*>("gitFileHistory");
        auto* files = history->findChild<QListWidget*>();
        QTRY_VERIFY(files && files->currentItem());
        auto* search = history->findChild<QLineEdit*>();
        QVERIFY(search);
        QTest::keyClick(search, Qt::Key_A, Qt::AltModifier | Qt::ShiftModifier);
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QDialog*>("gitAffectedFiles"), 10000);
        auto* dialog = window.findChild<QDialog*>("gitAffectedFiles");
        QCOMPARE(dialog->findChild<QListView*>()->model()->rowCount(), 2);
        dialog->close();
    }

    void rewordingHeadFromTheLogPreservesStaging() {
        TestRepo temp;
        temp.init();
        temp.git({"add", "other.txt"});
        const auto staged = temp.git({"diff", "--cached"});
        je::GitRepository repo;
        QWidget window;
        je::GitExtras extras(&window, &repo, [] { return nullptr; }, {}, {});
        je::GitLogPanel log(&repo, &extras, &window);
        repo.setProjectRoot(temp.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!repo.status().headOid.isEmpty(), 10000);
        window.show();
        log.show();
        auto* list = log.findChild<QTreeWidget*>("gitLogCommits");
        QTRY_VERIFY_WITH_TIMEOUT(list && list->currentItem(), 10000);
        QSignalSpy done(&repo, &je::GitRepository::commandFinished);
        QTimer accept;
        connect(&accept, &QTimer::timeout, this, [&accept] {
            if (auto* input = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
                accept.stop();
                input->setTextValue("reworded");
                input->accept();
            }
        });
        accept.start(20);
        QTest::keyClick(list, Qt::Key_F2);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 30000);
        QVERIFY2(done.at(0).first().toBool(), qPrintable(done.at(0).at(2).toString()));
        QCOMPARE(temp.git({"log", "-1", "--format=%s"}).trimmed(), "reworded");
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
    }

    void pendingSaveResumesTheOriginalCommitOnlyOnce() {
        TestRepo temp;
        temp.init();
        je::GitRepository repo;
        je::CommitPanel panel(&repo);
        repo.setProjectRoot(temp.dir.path());
        auto* button = panel.findChild<QPushButton*>("commitButton");
        auto* message = panel.findChild<QPlainTextEdit*>("commitMessage");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 10000);
        std::function<void()> resume;
        int saves = 0;
        panel.setSaveAll([&resume, &saves](std::function<void()> callback) {
            if (++saves > 1) {
                return true;
            }
            resume = std::move(callback);
            return false;
        });
        message->setPlainText("saved");
        QSignalSpy done(&repo, &je::GitRepository::commandFinished);
        button->click();
        QVERIFY(resume);
        resume();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 30000);
        QVERIFY2(done.at(0).first().toBool(), qPrintable(done.at(0).at(2).toString()));
        QCOMPARE(temp.git({"log", "-1", "--format=%s"}).trimmed(), "saved");
        QCOMPARE(saves, 2);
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
