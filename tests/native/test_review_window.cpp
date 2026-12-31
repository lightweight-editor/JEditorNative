// 主視窗裡的審查提示：真的語言伺服器、真的 coverage.py，檔案一變就不能再用舊的行號。
// Review hints in the main window, with a real language server and real coverage.py: once a file changes, old line numbers are not used.
#include "core/LanguageServers.h"
#include "core/Settings.h"
#include "ui/AgentMonitor.h"
#include "ui/CoveragePanel.h"
#include "ui/MainWindow.h"
#include "ui/ReviewPanel.h"

#include "GitFixture.h"
#include "RestoreWorkingDirectory.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QLabel>
#include <QListWidget>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTreeWidget>

namespace {

constexpr int kProbeTimeoutMs = 30000;
constexpr int kAnswerTimeoutMs = 30000;

const char* const kBefore = "def used() -> int:\n    return 1\n\n\nprint(used())\n";
const char* const kAfter = "def used() -> int:\n    return 1\n\n\ndef unused(count: int) -> int:\n    return count.missing\n\n\nprint(used())\n";

QStringList hintsOf(const je::ReviewPanel* panel) {
    QStringList lines;
    const auto* list = panel->findChild<QListWidget*>(QStringLiteral("reviewHints"));
    for (int i = 0; i < list->count(); ++i) {
        lines.append(list->item(i)->text());
    }
    return lines;
}

QAction* actionNamed(const je::MainWindow& window, const QString& text) {
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->text() == text) {
            return action;
        }
    }
    return nullptr;
}

}  // namespace

class TestReviewWindow : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import coverage"});
        if (python.isEmpty() || !probe.waitForFinished(kProbeTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("coverage is not installed for the test interpreter");
        }
        je::openSettings()->setValue(je::settings_keys::kInterpreter, python);
    }

    void projectReviewDoesNotAcknowledgeAgentTurns() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.show();
        window.startWith(dir.path());
        auto* agents = window.findChild<je::AgentMonitor*>();
        const auto now = QDateTime::currentDateTimeUtc();
        const QString terminal = je::agentTerminalName(770);
        QVERIFY(je::saveTerminalAgent(agents->folder(), {{}, "Agent", dir.path(), terminal, je::AgentSession::Phase::Done, {}, now}));
        QTRY_COMPARE_WITH_TIMEOUT(agents->agents().size(), 1, kAnswerTimeoutMs);
        const auto turn = agents->agents().first();
        window.showReview();
        QVERIFY(!agents->isSeen(turn));
        je::forgetTerminalAgents(agents->folder(), terminal);
    }

    void previousHintKeepsFocusInReview() {
        TestRepo repo;
        repo.init();
        repo.write("test_total.py", "total = 50\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "order"});
        repo.write("test_total.py", "total = 50  # noqa\n__test__ = False\n");
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.show();
        window.startWith(repo.dir.path());
        window.showReview();
        auto* panel = window.findChild<je::ReviewPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY_WITH_TIMEOUT(panel->hasShownDifference(), kAnswerTimeoutMs);
        const auto* hints = panel->findChild<QListWidget*>("reviewHints");
        QVERIFY(hints);
        QCOMPARE(hints->count(), 2);
        panel->setFocus();
        for (const int row : {1, 0, 1}) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_H, Qt::ShiftModifier);
            QCoreApplication::processEvents();
            QCOMPARE(hints->currentRow(), row);
            QVERIFY(panel->isAncestorOf(QApplication::focusWidget()));
        }
    }

    void hintsComeFromTheServerAndTheCoverage_data() {
        QTest::addColumn<QString>("command");
        QTest::newRow("ty") << (qEnvironmentVariableIsSet("JEDITOR_TEST_TY") ? u'"' + qEnvironmentVariable("JEDITOR_TEST_TY") + "\" server" : QString());
        const QString pyright = je::findProgram("basedpyright-langserver", {});
        QTest::newRow("basedpyright") << (pyright.isEmpty() ? QString() : u'"' + pyright + "\" --stdio");
    }

    void hintsComeFromTheServerAndTheCoverage() {
        QFETCH(QString, command);
        if (command.isEmpty()) {
            QSKIP("this language server is not installed");
        }
        je::openSettings()->setValue(QString(je::settings_keys::kServerPrefix) + "python", command);
        TestRepo repo;
        repo.init();
        repo.write("app.py", kBefore);
        repo.git({"add", "app.py"});
        repo.git({"commit", "-m", "app"});
        repo.write("app.py", kAfter);
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.show();
        window.startWith(QDir::cleanPath(repo.dir.path()));
        QTRY_VERIFY(window.openFile(repo.dir.filePath("app.py")) != nullptr);
        auto* coverage = window.findChild<je::CoveragePanel*>();
        QSignalSpy failed(coverage, &je::CoveragePanel::reportFailed);
        QAction* measure = actionNamed(window, QStringLiteral("Run with Coverage"));
        QAction* open = actionNamed(window, QStringLiteral("Review Changes"));
        QVERIFY(measure != nullptr && open != nullptr);
        measure->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!coverage->marks().isEmpty() || !failed.isEmpty(), kAnswerTimeoutMs);
        QVERIFY(failed.isEmpty());

        open->trigger();
        auto* panel = window.findChild<je::ReviewPanel*>();
        QVERIFY(panel != nullptr);
        auto* dock = window.findChild<QDockWidget*>("ReviewDock");
        QVERIFY(dock && dock->widget() == panel && dock->isVisible());
        QElapsedTimer timer;
        timer.start();
        // 伺服器對同一行可能有不只一則 / A server may have more than one thing to say about a line.
        const auto problems = [panel](const QString& line) { return hintsOf(panel).filter(line + QStringLiteral(": Problem in new code:")).filter(QStringLiteral("missing")).size(); };
        QTRY_VERIFY_WITH_TIMEOUT(problems(QStringLiteral("Line 6")) > 0, kAnswerTimeoutMs);
        qInfo("problems after %lld ms", timer.elapsed());
        const QStringList hints = hintsOf(panel);
        QCOMPARE(hints.filter(QStringLiteral("Line 6: Did not run")).size(), 1);
        QCOMPARE(hints.filter(QStringLiteral("Line 6")).size(), hints.size());

        // 又改了一次：覆蓋率的行號對不上，說明原因而不是標錯地方
        // Changed once more: the coverage lines no longer fit, so it says why instead of marking the wrong place.
        QTest::qWait(1100);
        repo.write("app.py", QByteArray("# first line\n") + kAfter);
        panel->refresh();
        const auto* note = panel->findChild<QLabel*>(QStringLiteral("reviewHintNote"));
        QTRY_VERIFY_WITH_TIMEOUT(note->text().contains(QStringLiteral("since coverage was measured")), kAnswerTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(problems(QStringLiteral("Line 7")) > 0, kAnswerTimeoutMs);
        QCOMPARE(hintsOf(panel).filter(QStringLiteral("Did not run")).size(), 0);
    }

    /// 從總覽開另一個工作樹的審查：第一次開新視窗，之後回到同一個視窗
    /// Reviewing another worktree from the overview opens a window the first time and returns to it after that.
    void anotherWorktreeIsReviewedInItsOwnWindow() {
        TestRepo repo;
        repo.init();
        QTemporaryDir parent;
        const QString linked = QDir::cleanPath(QDir(parent.path()).filePath("agent"));
        repo.git({"worktree", "add", "-b", "topic", linked});
        QFile file(linked + "/agent.py");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x = 1\n");
        file.close();
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        window.startWith(QDir::cleanPath(repo.dir.path()));
        const auto windows = [] {
            QList<je::MainWindow*> found;
            for (QWidget* widget : QApplication::topLevelWidgets()) {
                if (auto* each = qobject_cast<je::MainWindow*>(widget)) {
                    found.append(each);
                }
            }
            return found;
        };
        const auto review = [&window] {
            window.findChild<QDialog*>(QStringLiteral("worktreesDialog"));
            QTRY_VERIFY(actionNamed(window, QStringLiteral("Worktrees…")) != nullptr);
            actionNamed(window, QStringLiteral("Worktrees…"))->trigger();
            QTRY_VERIFY(window.findChild<QDialog*>(QStringLiteral("worktreesDialog")) != nullptr);
            auto* list = window.findChild<QDialog*>(QStringLiteral("worktreesDialog"))->findChild<QTreeWidget*>();
            QTRY_COMPARE_WITH_TIMEOUT(list->findItems(QStringLiteral("topic"), Qt::MatchExactly, 1).size(), 1, kAnswerTimeoutMs);
            emit list->itemActivated((list->setCurrentItem(list->findItems(QStringLiteral("topic"), Qt::MatchExactly, 1).first()), list->currentItem()), 0);
        };
        QTRY_VERIFY(window.findChild<QStatusBar*>() != nullptr);
        QTest::qWait(500);
        review();
        QTRY_COMPARE_WITH_TIMEOUT(windows().size(), 2, kAnswerTimeoutMs);
        je::MainWindow* other = windows().at(windows().at(0) == &window ? 1 : 0);
        QTRY_VERIFY_WITH_TIMEOUT(other->findChild<je::ReviewPanel*>() != nullptr && other->findChild<je::ReviewPanel*>()->review().files.size() == 1, kAnswerTimeoutMs);
        QCOMPARE(other->findChild<je::ReviewPanel*>()->review().files.first().change.path, QString("agent.py"));
        QVERIFY(window.findChild<je::ReviewPanel*>() == nullptr);
        review();
        QTest::qWait(500);
        QCOMPARE(windows().size(), 2);
        other->close();
        QTRY_COMPARE(windows().size(), 1);
    }
};

QTEST_MAIN(TestReviewWindow)
#include "test_review_window.moc"
