// 主視窗裡的 AI 代理：真的終端機裡執行的程式、輔助程式回報的狀態、狀態列、通知與審查。
// AI agents in the main window: a program in a real terminal, states reported by the helper, the status bar, notifications and the
// review.

#include "core/AgentSessions.h"
#include "core/Settings.h"
#include "ui/AgentMonitor.h"
#include "ui/GitWorktreeDialogs.h"
#include "ui/MainWindow.h"
#include "ui/NotificationCenter.h"
#include "ui/QuickOpenDialog.h"
#include "ui/ReviewPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/TestsPanel.h"

#include "GitFixture.h"
#include "RestoreWorkingDirectory.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QtTest>

using Phase = je::AgentSession::Phase;

namespace {

constexpr int kTimeoutMs = 20000;

QByteArray hookEvent(const char* name, const QString& folder) {
    return QStringLiteral(R"({"session_id":"s1","cwd":"%1","hook_event_name":"%2","tool_name":"Bash"})").arg(folder, QLatin1StringView(name)).toUtf8();
}

bool announced(const QWidget& window, const QString& title) {
    const auto& entries = je::NotificationCenter::of(&window)->log().entries();
    return std::any_of(entries.cbegin(), entries.cend(), [&title](const je::NotificationEntry& entry) { return entry.title == title; });
}

QAction* target(QMenu* menu, const QString& terminal) {
    for (QAction* action : menu->actions()) {
        if (action->text().endsWith(terminal)) {
            return action;
        }
    }
    return nullptr;
}

void checkRefused(je::MainWindow& window, const QString& text) {
    // 拒絕選單關閉時會自動刪除，趁同一輪讀取的回呼還沒結束就檢查它。
    // The refusal menu deletes itself on close. Check it in the same batch of callbacks as the paste decision.
    window.findChild<je::AgentMonitor*>()->refreshThen([&window] {
        auto* failed = window.findChild<QMenu*>("agentPasteFailed");
        QVERIFY(failed != nullptr);
        QCOMPARE(QApplication::clipboard()->text(), QString("untouched"));
        auto* copy = failed->findChild<QAction*>("copyForAgent");
        QVERIFY(copy != nullptr);
        copy->trigger();
        delete failed;
    });
    QTRY_COMPARE(QApplication::clipboard()->text(), text);
    QApplication::clipboard()->setText("untouched");
}

auto openTestAgent(je::MainWindow& window, const TestRepo& repo) {
    const QString root = QDir::cleanPath(QFileInfo(repo.dir.path()).canonicalFilePath());
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1200, 800);
    window.show();
    window.startWith(root);
    auto* panel = window.findChild<je::TerminalPanel*>();
    for (QWidget* parent = panel; parent != nullptr; parent = parent->parentWidget()) {
        parent->show();
    }
    return std::pair(panel->openCommand({QStringLiteral(JEDITOR_FAKE_AGENT)}, root, QProcessEnvironment::systemEnvironment(), "Agent"), root);
}

void visitNextAgent(const je::MainWindow& window) {
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->shortcut() == QKeySequence("Ctrl+Alt+Shift+A")) {
            action->trigger();
        }
    }
}

bool isReviewing(const je::MainWindow& window) {
    auto* review = window.findChild<je::ReviewPanel*>();
    return review != nullptr && review->isVisible();
}

void prepareWorktreeScripts(TestRepo& repo) {
    repo.init();
    repo.write("setup.py", "open('ready.txt', 'w').write('yes')\n");
    repo.write("agent.py", "import json, os, sys\n"
                           "json.dump([sys.argv[1:], os.path.exists('ready.txt'), os.getcwd(), os.environ['JEDITOR_TERMINAL']], open('started.json', 'w'))\n"
                           "input()\n");
    repo.git({"add", "."});
    repo.git({"commit", "-m", "scripts"});
}

QJsonArray startupReport(const QString& folder) {
    QFile started(folder + "/started.json");
    if (!started.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(started.readAll()).array();
}

}  // namespace

class TestAgents : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        je::openSettings()->clear();
        QDir(QDir(je::configDirectory()).filePath("agents")).removeRecursively();
    }

    void pasteRequiresTheSameTurnAndProject() {
        QTemporaryDir root;
        QTemporaryDir other;
        QFileSystemWatcher watcher;
        je::AgentMonitor monitor(root.filePath("agents"), &watcher);
        monitor.setProject(root.path());
        const QString terminal = je::agentTerminalName(870);
        je::AgentSession session{{}, "Codex", root.path(), terminal, Phase::Working, {}, QDateTime::currentDateTimeUtc()};
        monitor.report(session);
        monitor.refreshThen([] {});
        QTRY_COMPARE(monitor.agents().size(), 1);
        const je::AgentSession expected = monitor.agents().first();
        QVERIFY(monitor.canReceive(expected));

        monitor.refreshThen([] {});
        session.since = session.since.addSecs(1);
        monitor.report(session);
        bool checked = false;
        bool allowed = true;
        monitor.refreshThen([&] {
            allowed = monitor.canReceive(expected);
            checked = true;
        });
        QTRY_VERIFY(checked);
        QVERIFY(!allowed);
        const je::AgentSession next = monitor.agents().first();
        QVERIFY(monitor.canReceive(next));
        monitor.setProject(other.path());
        QVERIFY(!monitor.canReceive(next));
        QTRY_VERIFY(monitor.agents().isEmpty());
        QVERIFY(!monitor.canReceive(next));
    }

    void anExpiredCompletionCannotOpenReview() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.show();
        window.startWith(root);
        auto* agents = window.findChild<je::AgentMonitor*>();
        auto* status = window.findChild<QToolButton*>("AgentStatus");
        QVERIFY(je::recordAgentEvent(agents->folder(), hookEvent("Stop", root), "Agent", {}));
        QTRY_VERIFY_WITH_TIMEOUT(status->isVisible(), kTimeoutMs);
        const auto old = agents->agents().first();
        QCOMPARE(old.phase, Phase::Done);
        QVERIFY(je::recordAgentEvent(agents->folder(), hookEvent("PermissionRequest", root), "Agent", {}));
        status->click();
        bool checked = false;
        agents->refreshThen([&checked] { checked = true; });
        QTRY_VERIFY(checked);
        QVERIFY(!agents->isSeen(old));
        QCOMPARE(agents->agents().first().phase, Phase::Waiting);
        auto* review = window.findChild<je::ReviewPanel*>();
        QVERIFY(!review || !review->isVisible());
        QVERIFY(je::recordAgentEvent(agents->folder(), hookEvent("SessionEnd", root), "Agent", {}));
    }

    void theStatusBarFollowsAnAgentOutsideTheEditor() {
        TestRepo repo;
        repo.init();
        const QString root = QDir::cleanPath(repo.dir.path());
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        window.startWith(root);
        auto* agents = window.findChild<je::AgentMonitor*>();
        // macOS 要一秒左右才通知資料夾有變動 / macOS takes about a second to report a change in a folder.
        constexpr int kPatienceMs = 3000;
        agents->setDelays(kPatienceMs, 0);
        auto* status = window.findChild<QToolButton*>("AgentStatus");
        QVERIFY(!status->isVisible());
        const auto send = [&](const char* name) { return je::recordAgentEvent(agents->folder(), hookEvent(name, root), "Claude Code", {}); };
        QTRY_VERIFY(QDir(agents->folder()).exists());
        QTest::qWait(300);
        QVERIFY(send("UserPromptSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(status->isVisible(), kTimeoutMs);
        QCOMPARE(status->text(), QString("Claude Code is working"));
        // 很快就回答的不通知 / Answered quickly, so no notification.
        QVERIFY(send("PermissionRequest"));
        QTRY_COMPARE(status->text(), QString("Claude Code needs you"));
        QVERIFY(send("PostToolUse"));
        QTRY_COMPARE(status->text(), QString("Claude Code is working"));
        QTest::qWait(kPatienceMs + 200);
        QVERIFY(!announced(window, "Claude Code needs you"));
        QVERIFY(send("PermissionRequest"));
        QTRY_VERIFY_WITH_TIMEOUT(announced(window, "Claude Code needs you"), kTimeoutMs);
        QVERIFY(send("Stop"));
        QTRY_COMPARE(status->text(), QString("Claude Code is done"));
        QTRY_VERIFY(announced(window, "Claude Code is done"));
        // 做完的按下去就是審查，看過之後狀態列不再提 / A click on one that is done opens the review, and the status bar then drops it.
        status->click();
        QTRY_VERIFY(window.findChild<je::ReviewPanel*>() != nullptr);
        QVERIFY(!status->isVisible());
        QVERIFY(send("UserPromptSubmit"));
        QTRY_VERIFY(status->isVisible());
        QVERIFY(send("SessionEnd"));
        QTRY_VERIFY(!status->isVisible());
    }

    /// 程式的標題與通知要真的穿過系統的虛擬終端機 / The program's title and notifications really pass through the system's pseudo console.
    void aProgramInTheTerminalIsRecognized() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        TestRepo repo;
        repo.init();
        const QString root = QDir::cleanPath(repo.dir.path());
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.resize(1200, 800);
        window.show();
        window.startWith(root);
        auto* agents = window.findChild<je::AgentMonitor*>();
        auto* panel = window.findChild<je::TerminalPanel*>();
        auto* status = window.findChild<QToolButton*>("AgentStatus");
        QFile script(root + "/agent.py");
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("import json, os, subprocess, sys, time\n"
                     "sys.stdout.reconfigure(encoding=\"utf-8\")\n"
                     "def say(text):\n"
                     "    sys.stdout.write(text); sys.stdout.flush()\n"
                     "say(\"\\x1b]0;\\u2810 Fix the total\\x07working\\r\\n\")\n"
                     "input()\n"
                     "say(\"\\x1b]9;Approval requested\\x07\")\n"
                     "input()\n"
                     "say(\"\\x1b]0;\\u2733 Fix the total\\x07done\\r\\n\")\n"
                     "input()\n"
                     "event = {\"session_id\": \"real\", \"cwd\": os.getcwd(), \"hook_event_name\": \"PermissionRequest\", \"tool_name\": \"Edit\"}\n"
                     "subprocess.run([sys.argv[1], \"--agent-event\", \"Claude Code\"], input=json.dumps(event).encode(), check=True)\n"
                     "input()\n");
        script.close();
        QTRY_VERIFY(QDir(agents->folder()).exists());
        QTest::qWait(300);
        panel->show();
        window.findChild<QTabWidget*>();
        je::TerminalWidget* terminal = panel->openCommand({python, script.fileName(), QStringLiteral(JEDITOR_MCP_HELPER)}, root, QProcessEnvironment::systemEnvironment(), "Agent");
        QVERIFY(terminal != nullptr);
        for (QWidget* parent = panel; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        const auto enter = [terminal] { QTest::keyClick(terminal, Qt::Key_Return); };
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Fix the total is working"), kTimeoutMs);
        auto* tabs = panel->findChild<QTabWidget*>();
        QVERIFY(!tabs->tabIcon(0).isNull());
        enter();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Fix the total needs you"), kTimeoutMs);
        QCOMPARE(agents->agents().first().message, QString("Approval requested"));
        enter();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Fix the total is done"), kTimeoutMs);
        // 代理自己回報之後就用它的 / Once the agent reports for itself, that is what counts.
        enter();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Claude Code needs you"), kTimeoutMs);
        QCOMPARE(agents->agents().size(), 1);
        QCOMPARE(agents->agents().first().terminal, terminal->name());
        status->click();
        QCOMPARE(panel->currentTerminal(), terminal);
        enter();
        QTRY_VERIFY_WITH_TIMEOUT(agents->agents().isEmpty(), kTimeoutMs);
        QTRY_VERIFY(!status->isVisible());
        QVERIFY(tabs->tabIcon(0).isNull());
    }

private:
    static void writePasteProbe(QFile& script) {
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("import os, sys\n"
                     "sys.stdout.reconfigure(encoding='utf-8')\n"
                     "if os.name == 'nt':\n"
                     "    import ctypes\n"
                     "    kernel = ctypes.windll.kernel32\n"
                     "    kernel.SetConsoleMode(ctypes.c_void_p(kernel.GetStdHandle(-10)), 0x0200)\n"
                     "else:\n"
                     "    import tty\n"
                     "    tty.setraw(0)\n"
                     "sys.stdout.write('\\x1b[?2004h\\x1b]0;\\u2810 ' + sys.argv[1] + '\\x07')\n"
                     "sys.stdout.flush()\n"
                     "data = b''\n"
                     "while b'\\x1b[201~' not in data:\n"
                     "    data += os.read(0, 4096)\n"
                     "    open(sys.argv[1] + '.raw', 'wb').write(data)\n"
                     "open(sys.argv[1] + '.part', 'wb').write(data)\n"
                     "os.replace(sys.argv[1] + '.part', sys.argv[1] + '.txt')\n"
                     "os.read(0, 1)\n");
        script.close();
    }

    static void checkSameNames(je::MainWindow& window, const QString& root, const QStringList& names, const QString& text) {
        auto* source = window.findChild<je::TestsPanel*>();
        auto* agents = window.findChild<je::AgentMonitor*>();
        const auto report = [&](const QString& name, const QString& event) {
            const QString json = QStringLiteral(R"({"session_id":"%1","cwd":"%2","hook_event_name":"%3"})").arg(name, root, event);
            return je::recordAgentEvent(agents->folder(), json.toUtf8(), "Codex", name);
        };
        for (const QString& name : std::as_const(names)) {
            QVERIFY(report(name, "UserPromptSubmit"));
        }
        QTRY_VERIFY(agents->agents().size() == 2 && agents->agents().first().reportsItself() && agents->agents().last().reportsItself());
        emit source->sendRequested(text);
        QPointer<QMenu> menu = window.findChild<QMenu*>("agentTargets");
        QVERIFY(menu != nullptr);
        QAction* one = target(menu, names.first());
        QAction* two = target(menu, names.last());
        QVERIFY(one != nullptr);
        QVERIFY(two != nullptr);
        QVERIFY(one->text().startsWith("Codex"));
        QVERIFY(two->text().startsWith("Codex"));
        QVERIFY(one->text().contains(QDir::toNativeSeparators(root).replace(u'&', "&&")));
        QApplication::clipboard()->setText("untouched");
        QVERIFY(report(names.first(), "PermissionRequest"));
        one->trigger();
        delete menu;
        checkRefused(window, text);
        QVERIFY(!QFileInfo::exists(root + "/One.raw"));
        QVERIFY(!QFileInfo::exists(root + "/Two.raw"));
    }

private slots:
    void startOrCopyWithoutAnAgent() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        window.startWith(dir.path());
        auto* source = window.findChild<je::TestsPanel*>();
        const QString text = "These tests fail:\n\nFAILED test_a.py::test_b\n";
        // 沒有代理時可以啟動一個，或只複製 / Without an agent one can be started, or the text just copied.
        QApplication::clipboard()->clear();
        emit source->sendRequested(text);
        QPointer<QMenu> offers = window.findChild<QMenu*>("agentTargets");
        QVERIFY(offers != nullptr);
        QCOMPARE(offers->activeAction(), offers->findChild<QAction*>("startAgentWithText"));
        QTimer::singleShot(0, &window, [&window, &text] {
            auto* dialog = window.findChild<QDialog*>("startAgentDialog");
            QVERIFY(dialog != nullptr);
            QCOMPARE(dialog->findChild<QPlainTextEdit*>("agentPrompt")->toPlainText(), text);
            dialog->reject();
        });
        offers->activeAction()->trigger();
        QVERIFY(QApplication::clipboard()->text().isEmpty());
        // 對話方塊開著時，選單可能已經關掉並刪除 / The menu may have been closed and deleted while the dialog was open.
        delete offers;
        emit source->sendRequested(text);
        offers = window.findChild<QMenu*>("agentTargets");
        offers->findChild<QAction*>("copyForAgent")->trigger();
        QCOMPARE(QApplication::clipboard()->text(), text);
        delete offers;
    }

    /// 文字只放進選定代理的輸入欄；它在等核准時不貼，免得被當成回答
    /// Text goes into the chosen agent's input only, and not while it waits for approval, where it could pass for the answer.
    void textGoesToTheChosenAgent() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(QFileInfo(dir.path()).canonicalFilePath());
        QFile script(root + "/agent.py");
        writePasteProbe(script);
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.resize(1200, 800);
        window.show();
        window.startWith(root);
        auto* agents = window.findChild<je::AgentMonitor*>();
        auto* panel = window.findChild<je::TerminalPanel*>();
        auto* source = window.findChild<je::TestsPanel*>();
        for (QWidget* parent = panel; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        const QString text = "These tests fail:\n\nFAILED test_a.py::test_b\n";
        QStringList names;
        for (const char* name : {"One", "Two"}) {
            names.append(panel->openCommand({python, script.fileName(), name}, root, QProcessEnvironment::systemEnvironment(), name)->name());
            QTRY_COMPARE_WITH_TIMEOUT(agents->agents().size(), names.size(), kTimeoutMs);
        }
        checkSameNames(window, root, names, text);

        emit source->sendRequested(text);
        QPointer<QMenu> menu = window.findChild<QMenu*>("agentTargets");
        QVERIFY(menu != nullptr);
        QAction* two = target(menu, names.last());
        QVERIFY(two != nullptr);
        two->trigger();
        delete menu;
        QFile got(root + "/Two.txt");
        QTRY_VERIFY_WITH_TIMEOUT(got.exists(), kTimeoutMs);
        QVERIFY(got.open(QIODevice::ReadOnly));
        // 換行變成終端機的 CR，但都在貼上的範圍內，沒有送出 / Line breaks become the terminal's CR inside the paste, so nothing is submitted.
        QCOMPARE(QString::fromUtf8(got.readAll()).replace(u'\r', u'\n'), "\x1b[200~" + text + "\x1b[201~");
        QCOMPARE(panel->currentTerminal()->name(), names.last());
        QVERIFY(!QFileInfo::exists(root + "/One.txt"));

        emit source->sendRequested(text);
        menu = window.findChild<QMenu*>("agentTargets");
        QVERIFY(menu != nullptr);
        two = target(menu, names.last());
        QVERIFY(two != nullptr);
        delete panel->terminalNamed(names.last());
        two->trigger();
        delete menu;
        checkRefused(window, text);
        QTRY_COMPARE(agents->agents().size(), 1);
        QCOMPARE(agents->agents().first().phase, Phase::Waiting);
        emit source->sendRequested(text);
        checkRefused(window, text);
        QTest::qWait(300);
        QVERIFY(!QFileInfo::exists(root + "/One.raw"));
    }

    /// 一個快捷鍵走過兩個視窗裡需要人的代理，看過的不再算；搜尋視窗也找得到代理與工作樹
    /// One shortcut goes through the agents that need somebody in two windows, leaving out what was seen. The search window finds agents and
    /// worktrees as well.
    void theNextAgentIsInAnotherWindow() {
        TestRepo first;
        first.init();
        TestRepo second;
        second.init();
        QTemporaryDir other;
        const QString linked = QDir::cleanPath(QFileInfo(other.path()).canonicalFilePath() + "/linked");
        first.git({"worktree", "add", "-b", "feature-x", linked});
        const RestoreWorkingDirectory restore;
        je::MainWindow one;
        je::MainWindow two;
        const auto [terminalOne, rootOne] = openTestAgent(one, first);
        const auto [terminalTwo, rootTwo] = openTestAgent(two, second);
        QVERIFY(terminalOne != nullptr && terminalTwo != nullptr);
        auto* agents = one.findChild<je::AgentMonitor*>();
        QTRY_VERIFY(QDir(agents->folder()).exists());
        const auto say = [&](const char* id, const char* event, const QString& root, const QString& terminal) {
            const QString json = QStringLiteral(R"({"session_id":"%1","cwd":"%2","hook_event_name":"%3","tool_name":"Bash"})").arg(QLatin1StringView(id), root, QLatin1StringView(event));
            return je::recordAgentEvent(agents->folder(), json.toUtf8(), "Codex", terminal);
        };
        QVERIFY(say("a", "PermissionRequest", rootOne, terminalOne->name()));
        QTRY_COMPARE_WITH_TIMEOUT(agents->needYou().size(), 1, kTimeoutMs);
        QVERIFY(say("b", "PermissionRequest", rootTwo, terminalTwo->name()));
        QTRY_COMPARE_WITH_TIMEOUT(agents->needYou().size(), 2, kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(two.findChild<je::AgentMonitor*>()->needYou().size(), 2, kTimeoutMs);
        visitNextAgent(one);
        QTRY_COMPARE(QApplication::focusWidget(), terminalOne);
        visitNextAgent(one);
        QTRY_COMPARE(QApplication::focusWidget(), terminalTwo);
        visitNextAgent(two);
        QTRY_COMPARE(QApplication::focusWidget(), terminalOne);
        // 終端機不能把這個快捷鍵吃掉 / The terminal must not swallow this shortcut.
        QKeyEvent key(QEvent::ShortcutOverride, Qt::Key_A, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
        key.ignore();
        QApplication::sendEvent(terminalOne, &key);
        QVERIFY(!key.isAccepted());

        // 做完的帶到它的審查，看過之後所有視窗都不再算 / One that is done leads to its review, and once seen counts nowhere any more.
        QVERIFY(say("a", "UserPromptSubmit", rootOne, terminalOne->name()) && say("b", "Stop", rootTwo, terminalTwo->name()));
        QTRY_VERIFY_WITH_TIMEOUT(agents->needYou().size() == 1 && agents->needYou().first().phase == Phase::Done, kTimeoutMs);
        QVERIFY(!isReviewing(two));
        visitNextAgent(one);
        QTRY_VERIFY(isReviewing(two));
        QVERIFY(!isReviewing(one));
        QTRY_VERIFY_WITH_TIMEOUT(agents->needYou().isEmpty(), kTimeoutMs);
        QCOMPARE(QApplication::activeWindow(), &two);
        visitNextAgent(one);
        QCOMPARE(one.statusBar()->currentMessage(), QString("No agent in the editor's terminals needs you"));

        const auto places = [&] {
            auto* dialog = one.findChild<je::QuickOpenDialog*>();
            QStringList found;
            auto* list = dialog->findChild<QListWidget*>();
            for (int row = 0; row < list->count(); ++row) {
                found.append(list->item(row)->text());
            }
            return found.join(u'\n');
        };
        one.activateWindow();
        for (QAction* action : one.findChildren<QAction*>()) {
            if (action->text().startsWith("Search Everywhere\t")) {
                action->trigger();
            }
        }
        QTRY_VERIFY(one.findChild<je::QuickOpenDialog*>() != nullptr);
        auto* query = one.findChild<je::QuickOpenDialog*>()->findChild<QLineEdit*>();
        query->setText("feature-x");
        QTRY_VERIFY_WITH_TIMEOUT(places().contains("feature-x"), kTimeoutMs);
        query->setText("Codex");
        QTRY_VERIFY_WITH_TIMEOUT(places().contains(QFileInfo(rootTwo).fileName()), kTimeoutMs);
    }

    /// 從總覽新增工作樹：先跑準備指令，再在它自己的視窗啟動代理
    /// A new worktree from the overview: the setup runs first, then the agent starts in the worktree's own window.
    void aNewWorktreeStartsItsAgent() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        TestRepo repo;
        prepareWorktreeScripts(repo);
        QTemporaryDir other;
        const QString folder = QDir::cleanPath(other.filePath("linked"));
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        window.startWith(QDir::cleanPath(repo.dir.path()));
        QAction* open = nullptr;
        for (QAction* action : window.findChildren<QAction*>()) {
            open = action->text().remove(u'&') == "Worktrees…" ? action : open;
        }
        QVERIFY(open != nullptr);
        // 倉庫找到之前按了沒有作用 / It does nothing until the repository has been found.
        je::GitWorktreesDialog* overview = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((open->trigger(), overview = window.findChild<je::GitWorktreesDialog*>()) != nullptr, kTimeoutMs);
        QPushButton* add = nullptr;
        for (QPushButton* button : overview->findChildren<QPushButton*>()) {
            add = button->text() == "New Worktree…" ? button : add;
        }
        QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled(), kTimeoutMs);
        const QString prompt = "Fix \"the total\" & %PATH%\n--then test";
        bool filled = false;
        QTimer fill;
        connect(&fill, &QTimer::timeout, this, [&] {
            auto* dialog = overview->findChild<QDialog*>("newWorktreeDialog");
            if (dialog == nullptr || filled) {
                return;
            }
            filled = true;
            dialog->findChild<QComboBox*>("worktreeBranch")->setCurrentText("feature");
            dialog->findChild<QLineEdit*>("worktreePath")->setText(folder);
            dialog->findChild<QPlainTextEdit*>("worktreeSetup")->setPlainText(QStringLiteral("\"%1\" setup.py").arg(python));
            auto* agent = dialog->findChild<QComboBox*>("agentChoice");
            agent->setCurrentIndex(agent->findData("other"));
            dialog->findChild<QLineEdit*>("agentCommand")->setText(QStringLiteral("\"%1\" agent.py").arg(QDir::cleanPath(python)));
            dialog->findChild<QPlainTextEdit*>("agentPrompt")->setPlainText(prompt);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        fill.start(50);
        add->click();
        QTRY_VERIFY_WITH_TIMEOUT(filled, kTimeoutMs);
        fill.stop();
        QJsonArray values;
        QTRY_VERIFY_WITH_TIMEOUT((values = startupReport(folder)).size() == 4, kTimeoutMs);
        QCOMPARE(values.at(0).toArray(), QJsonArray({"--", prompt}));
        QCOMPARE(values.at(1).toBool(), true);
        QCOMPARE(QFileInfo(values.at(2).toString()).canonicalFilePath(), QFileInfo(folder).canonicalFilePath());
        QVERIFY(!values.at(3).toString().isEmpty());
        je::MainWindow* second = nullptr;
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            auto* candidate = qobject_cast<je::MainWindow*>(widget);
            second = candidate != nullptr && candidate != &window ? candidate : second;
        }
        QVERIFY(second != nullptr);
        QVERIFY(second->findChild<je::TerminalPanel*>()->terminalNamed(values.at(3).toString()) != nullptr);
        // 準備指令下次會先填好，只存在這台電腦 / The setup is filled in the next time, and is kept on this computer only.
        QVERIFY(!je::openSettings()->value(je::projectKey(QDir::cleanPath(repo.dir.path()), "worktreeSetup")).toString().isEmpty());
        // 視窗關閉時終端機還在執行：代理跟著結束 / The window closes while its terminal still runs, and the agent ends with it.
        const QString agentsFolder = window.findChild<je::AgentMonitor*>()->folder();
        const auto known = [&agentsFolder, terminal = values.at(3).toString()] {
            const QList<je::AgentSession> all = je::readAgentSessions(agentsFolder);
            return std::any_of(all.cbegin(), all.cend(), [&terminal](const je::AgentSession& each) { return each.terminal == terminal; });
        };
        QVERIFY(je::saveTerminalAgent(agentsFolder, {{}, "Agent", folder, values.at(3).toString(), Phase::Working, {}, QDateTime::currentDateTimeUtc()}));
        QVERIFY(known());
        delete second;
        QTRY_VERIFY(!known());
    }
};

QTEST_MAIN(TestAgents)
#include "test_agents.moc"
