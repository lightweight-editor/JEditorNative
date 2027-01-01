// 代理工具視窗：清單、送出與中斷、別的視窗的代理，以及用量與額度的畫面。
// The Agents tool window: the list, sending and interrupting, agents of other windows, and what the usage and the limits look like.

#include "ChooseDialogFile.h"
#include "RestoreWorkingDirectory.h"

#include "core/AgentSessions.h"
#include "core/AgentLimitWatch.h"
#include "core/AgentUsage.h"
#include "core/LaunchRequest.h"
#include "core/HandoffReply.h"
#include "ui/HandoffTransfer.h"
#include "ui/HandoffImpactView.h"
#include "core/WorktreeComparison.h"
#include <QCheckBox>
#include "core/ProcessList.h"
#include "core/PriceUpdates.h"
#include "core/Settings.h"
#include "core/ReviewComments.h"
#include "core/WorkflowLibrary.h"
#include "core/TerminalKeys.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/AgentWorkflows.h"
#include "ui/WorkflowLink.h"
#include "ui/AgentLimitsView.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentPanel.h"
#include "ui/AgentUsageView.h"
#include "ui/AgentWatch.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/NotificationCenter.h"
#include "ui/ReviewPanel.h"
#include "ui/SettingsDialog.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/TestsPanel.h"
#include "ui/SequenceRuns.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QDialogButtonBox>
#include <QTimer>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

using Phase = je::AgentSession::Phase;

namespace {

constexpr int kTimeoutMs = 20000;
constexpr int kReproductionColumn = 2;

/// 把收到的位元組逐次寫進檔案的假代理 / A stand-in for an agent that writes every byte it gets to a file.
constexpr char kAgentScript[] = "import os, sys\n"
                                "sys.stdout.reconfigure(encoding='utf-8')\n"
                                "if os.name == 'nt':\n"
                                "    import ctypes\n"
                                "    kernel = ctypes.windll.kernel32\n"
                                "    kernel.SetConsoleMode(ctypes.c_void_p(kernel.GetStdHandle(-10)), 0x0200)\n"
                                "else:\n"
                                "    import tty\n"
                                "    tty.setraw(0)\n"
                                "sys.stdout.write('\\x1b[?2004h\\x1b]0;\\u2810 Fix the total\\x07')\n"
                                "sys.stdout.flush()\n"
                                "while True:\n"
                                "    data = sys.stdin.buffer.read1(4096)\n"
                                "    with open('got.bin', 'ab') as got:\n"
                                "        got.write(data)\n";

void write(const QString& path, const QByteArray& content) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray claudeReply(const QString& id, const QString& folder, const QString& model, int output) {
    return QStringLiteral(R"j({"cwd":"%1","message":{"id":"%2","model":"%3","usage":{"input_tokens":0,"output_tokens":%4}},"requestId":"%2","type":"assistant","timestamp":"%5"})j")
               .arg(folder, id, model).arg(output).arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)).toUtf8() + '\n';
}

/// Claude Code 登記自己的工作階段 / Claude Code registering a session of its own.
QByteArray claudeSession(qint64 process, const QString& id, const QString& folder, const QString& status) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    return QJsonDocument(QJsonObject{{"pid", process}, {"sessionId", id}, {"cwd", folder}, {"startedAt", now}, {"statusUpdatedAt", now}, {"status", status}, {"name", "Fix the total"}}).toJson();
}

/// 把假代理放進 PATH / Puts a stand-in for an agent into PATH.
struct FakeProgram {
    QTemporaryDir dir;
    QByteArray before = qgetenv("PATH");

    explicit FakeProgram(const QString& name) {
#ifdef Q_OS_WIN
        const QString program = dir.filePath(name + ".exe");
#else
        const QString program = dir.filePath(name);
#endif
        QVERIFY(QFile::copy(QStringLiteral(JEDITOR_FAKE_AGENT), program));
        qputenv("PATH", (QDir::toNativeSeparators(dir.path()) + QDir::listSeparator()).toLocal8Bit() + before);
    }
    ~FakeProgram() { qputenv("PATH", before); }
};

/// Codex 的一段對話 / A conversation of Codex.
void codexConversation(const QString& id, const QString& folder, const QString& prompt) {
    write(qEnvironmentVariable("CODEX_HOME") + "/sessions/2026/12/26/rollout-" + id + ".jsonl",
          QStringLiteral(R"j({"type":"session_meta","payload":{"id":"%1","cwd":"%2","source":"cli"}})j").arg(id, folder).toUtf8() + '\n'
              + QStringLiteral(R"j({"type":"response_item","payload":{"type":"message","role":"user","content":[{"type":"input_text","text":"%1"}]}})j").arg(prompt).toUtf8() + '\n');
}

QAction* menuAction(const QWidget& window, const QString& text) {
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->text().remove(u'&') == text) {
            return action;
        }
    }
    return nullptr;
}

struct Window {
    QTemporaryDir dir;
    RestoreWorkingDirectory restore;
    QString root = QDir::cleanPath(QFileInfo(dir.path()).canonicalFilePath());
    je::MainWindow window;
    je::AgentMonitor* agents = nullptr;
    je::AgentPanel* panel = nullptr;

    Window() {
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.resize(1200, 900);
        window.show();
        window.startWith(root);
        agents = window.findChild<je::AgentMonitor*>();
        // 預設就是開著的 / It is open by default.
        panel = window.findChild<je::AgentPanel*>();
    }
    ~Window() {
        QTimer::singleShot(0, &window, [] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()); box && box->objectName() == "handoffRelease") {
                box->button(QMessageBox::Yes)->click();
            }
        });
        // 真的關閉才會記住版面 / Only a real close remembers the layout.
        window.close();
    }
    /// 這個資料夾的代理；電腦上可能還有別的，例如開發者自己的 / The agent of this folder. The computer may run others, such as the developer's own.
    QListWidgetItem* row(const QString& folder) const {
        const auto found = find<QListWidget>("agentList")->findItems(QFileInfo(folder).fileName(), Qt::MatchContains);
        return found.isEmpty() ? nullptr : found.first();
    }
    QString text(const QString& folder) const {
        const QListWidgetItem* item = row(folder);
        return item != nullptr ? item->text() : QString();
    }
    /// 不等下一次掃描 / Without waiting for the next scan.
    void look() const { emit agents->changed(); }
    template <typename T>
    T* find(const char* name) const { return panel->findChild<T*>(QLatin1StringView(name)); }
};

void onDialog(je::AgentHandoffDialog* draft, const char* control, std::function<void(QDialog*)> action) {
    auto* timer = new QTimer(draft);
    QObject::connect(timer, &QTimer::timeout, draft, [draft, control, timer, action = std::move(action)] {
        auto* item = draft->findChild<QWidget*>(QLatin1StringView(control));
        if (item && item->isVisible() && item->window() == QApplication::activeModalWidget()) {
            timer->stop();
            timer->deleteLater();
            action(qobject_cast<QDialog*>(item->window()));
        }
    });
    timer->start(20);
}

void chooseJson(je::AgentHandoffDialog* draft, const char* button, const QString& path, const QByteArray& content) {
    write(path, content);
    const auto previous = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTimer::singleShot(0, draft, [path] {
        if (auto* chooser = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            QVERIFY2(chooseDialogFile(chooser, path), qPrintable(path));
        }
    });
    draft->findChild<QPushButton*>(QLatin1StringView(button))->click();
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previous);
}

void addPart(QDialog* plan, const QString& name, const QList<int>& rows) {
    plan->findChild<QLineEdit*>("teamName")->setText(name);
    plan->findChild<QPushButton*>("teamAdd")->click();
    auto* items = plan->findChild<QTreeWidget*>("teamItems");
    for (int row : rows) {
        items->topLevelItem(row)->setCheckState(0, Qt::Checked);
    }
}

void planSelfCheck(je::AgentHandoffDialog* draft) {
    QTimer::singleShot(0, draft, [draft] {
        draft->findChild<QLineEdit*>("handoffCondition")->setText("Check totals");
        draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    draft->findChild<QPushButton*>("handoffTerms")->click();
    onDialog(draft, "teamName", [draft](QDialog* plan) {
        plan->findChild<QComboBox*>("teamRole")->setCurrentIndex(static_cast<int>(je::PartRole::Self));
        addPart(plan, "My check", {0});
        plan->findChild<QPushButton*>("teamConfirm")->click();
        draft->invalidateTeamReview();
        plan->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
    });
    draft->findChild<QPushButton*>("handoffTeam")->click();
}

void chooseDecision(QDialog* dialog, je::HandoffDecision decision) {
    auto* choice = dialog->findChild<QComboBox*>("integrationChoice");
    choice->setCurrentIndex(choice->findData(static_cast<int>(decision)));
}

void saveIntegration(je::AgentHandoffDialog* draft, je::HandoffDecision decision, std::function<void(QDialog*)> beforeSave) {
    onDialog(draft, "integrationChoice", [decision, beforeSave = std::move(beforeSave)](QDialog* dialog) {
        chooseDecision(dialog, decision);
        beforeSave(dialog);
        auto* save = dialog->findChild<QPushButton*>("integrationSave");
        if (!save->isEnabled()) {
            dialog->reject();
            QFAIL("The reviewed version should allow this decision");
        }
        save->click();
    });
    draft->findChild<QPushButton*>("handoffIntegration")->click();
}

void acceptPlanRelease(QMessageBox::StandardButton answer) {
    QTimer::singleShot(0, [answer] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            box->button(answer)->click();
        }
    });
}

void offerReassignment(je::AgentHandoffDialog* draft, const QString& name, bool self, bool cancel) {
    onDialog(draft, "teamName", [draft](QDialog* plan) {
        draft->invalidateTeamReview();
        plan->findChild<QPushButton*>("teamPrepare")->click();
    });
    onDialog(draft, "reassignName", [name, self, cancel](QDialog* dialog) {
        dialog->findChild<QLineEdit*>("reassignName")->setText(name);
        dialog->findChild<QCheckBox*>("reassignSelf")->setChecked(self);
        if (cancel) {
            dialog->reject();
        } else {
            dialog->findChild<QPushButton*>("reassignPrepare")->click();
        }
    });
    draft->openTeam();
}

je::TerminalWidget* startAgent(Window& w, const QString& name) {
    auto* terminals = w.window.findChild<je::TerminalPanel*>();
    for (QWidget* parent = terminals; parent; parent = parent->parentWidget()) {
        parent->show();
    }
    const QString script = w.root + u'/' + name + ".py";
    write(script, QByteArray(kAgentScript).replace("got.bin", name.toUtf8() + ".bin"));
    return terminals->openCommand({qEnvironmentVariable("JEDITOR_TEST_PYTHON"), script}, w.root,
                                  QProcessEnvironment::systemEnvironment(), name);
}

void askForGaps(je::AgentHandoffDialog* draft, const QString& changedFile = {}) {
    onDialog(draft, "integrationRows", [draft, changedFile](QDialog* check) {
        check->findChild<QTreeWidget*>("integrationRows")->topLevelItem(0)->setCheckState(kReproductionColumn, Qt::Checked);
        for (auto* combo : check->findChildren<QComboBox*>()) {
            const int owner = combo->findText("Original");
            if (owner > 0) {
                combo->setCurrentIndex(owner);
                emit combo->activated(owner);
            }
        }
        for (auto* action : check->findChildren<QPushButton*>()) {
            if (action->text() == "Return gaps" && action->isEnabled()) {
                if (!changedFile.isEmpty()) write(changedFile, "updated\n");
                draft->invalidateTeamReview();
                action->click();
                return;
            }
        }
        check->reject();
    });
    draft->findChild<QPushButton*>("handoffIntegration")->click();
}

void prepareAssignment(je::AgentHandoffDialog* draft) {
    QTimer::singleShot(0, draft, [draft] {
        draft->findChild<QLineEdit*>("handoffCondition")->setText("Check cart");
        draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    draft->findChild<QPushButton*>("handoffTerms")->click();
    onDialog(draft, "teamName", [](QDialog* plan) {
        addPart(plan, "Original", {0});
        plan->findChild<QPushButton*>("teamPrepare")->click();
    });
    draft->openTeam();
}

void checkTrialDraft(Window& w, const je::SequenceSample& sample, const QString& path, const je::HandoffPackage& source) {
    auto* runs = w.window.findChild<je::TestsPanel*>()->sequences();
    QTimer poll;
    int parts = 0;
    QObject::connect(&poll, &QTimer::timeout, &w.window, [&] {
        auto* plan = w.window.findChild<QComboBox*>("teamParts");
        if (!plan || !plan->isVisible()) return;
        parts = plan->count();
        qobject_cast<QDialog*>(plan->window())->reject();
    });
    poll.start(20);
    emit runs->draftRequested(sample.trial.session, runs->summary(sample, false, true, "Pass"), true);
    QTRY_COMPARE_WITH_TIMEOUT(parts, 2, kTimeoutMs);
    poll.stop();
    auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
    QVERIFY(!runs->references(sample.trial.session).isEmpty());
    je::HandoffTransfer transfer(draft);
    transfer.open();
    auto* items = draft->findChild<QListWidget*>("packageItems");
    transfer.readFile(path);
    QTRY_COMPARE_WITH_TIMEOUT(items->count(), 2, kTimeoutMs);
    items->item(0)->setCheckState(Qt::Checked);
    items->item(1)->setCheckState(Qt::Checked);
    draft->findChild<QPushButton*>("packageKeep")->click();
    draft->findChild<QListWidget*>("packageInbox")->setCurrentRow(0);
    QByteArray preview;
    bool scoped = false;
    QTimer::singleShot(0, draft, [&] {
        auto* selector = draft->findChild<QComboBox*>("replyItems");
        auto* choices = draft->findChild<QComboBox*>("replyTrials");
        const bool hasOne = choices && choices->count() == 1;
        draft->findChild<QComboBox*>("replyState")->setCurrentIndex(1);
        if (hasOne) draft->findChild<QPushButton*>("replyUseTrial")->click();
        preview = draft->findChild<QPlainTextEdit*>("replyPreview")->toPlainText().toUtf8();
        selector->setCurrentIndex(1);
        scoped = hasOne && choices->count() == 0;
        qobject_cast<QDialog*>(selector->window())->reject();
    });
    draft->findChild<QPushButton*>("packageReply")->click();
    QVERIFY(scoped);
    const auto result = je::decodeReply(preview);
    QVERIFY2(result.sheet, qPrintable(result.error));
    QCOMPARE(result.sheet->source, je::reference(source));
    QVERIFY(result.sheet->items.first().observation.contains("sequence1"));
    QVERIFY(!preview.contains("test_secret"));
    runs->remove(sample.trial.session);
    QVERIFY(runs->observations(je::reference(source), "1").isEmpty());
}

}  // namespace

class TestAgentPanel : public QObject {
    Q_OBJECT

private slots:
    void init() {
        je::openSettings()->clear();
        for (const QString& folder : {QDir(je::configDirectory()).filePath("agents"), qEnvironmentVariable("CLAUDE_CONFIG_DIR"), qEnvironmentVariable("CODEX_HOME")}) {
            QVERIFY(folder.contains("test_agent_panel"));
            QDir(folder).removeRecursively();
        }
        QFile::remove(QDir(je::configDirectory()).filePath("agent-usage.json"));
        QFile::remove(QDir(je::configDirectory()).filePath(je::kClaudeLimitsFile));
    }

    // 對話框裡的行號從 1 開始，編輯器從 0 開始 / Lines count from 1 in the dialog and from 0 in the editor.
    void aCommentsPlaceOpensAtItsLine() {
        Window w;
        const QString path = w.root + "/place.txt";
        write(path, "one\ntwo\nthree\nfour\n");
        const je::CodeEditor* editor = w.window.openFile(path);
        QVERIFY(editor != nullptr);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QVERIFY(draft != nullptr);
        emit draft->locationRequested(path, 3);
        QCOMPARE(editor->textCursor().blockNumber(), 2);
        QCOMPARE(editor->textCursor().positionInBlock(), 0);
        draft->reject();
    }

    void scopeAgreementChangesOnlyThePreviewUntilSaved() {
        Window w;
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QTimer::singleShot(0, draft, [draft] {
            draft->findChild<QPlainTextEdit*>("handoffScope")->setPlainText("src/\nsrc/cart/");
            draft->findChild<QLineEdit*>("handoffCondition")->setText("Cart total");
            draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        draft->findChild<QPushButton*>("handoffTerms")->click();
        QString before;
        QString staged;
        int minimum = 0;
        onDialog(draft, "teamName", [&](QDialog* plan) {
            addPart(plan, "Prices", {0, 2});
            addPart(plan, "Cart", {1, 2});
            minimum = plan->minimumSizeHint().width();
            before = plan->findChild<QPlainTextEdit*>("teamPreview")->toPlainText();
            onDialog(draft, "scopeIssues", [&](QDialog* scopes) {
                QTest::keyClick(scopes->findChild<QComboBox*>("scopeAction"), Qt::Key_Down);
                staged = scopes->findChild<QPlainTextEdit*>("scopePreview")->toPlainText();
                QTest::keyClick(scopes->findChild<QPushButton*>("scopeApply"), Qt::Key_Space);
                QTest::keyClick(scopes->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save), Qt::Key_Space);
            });
            QTest::keyClick(plan->findChild<QPushButton*>("teamScopes"), Qt::Key_Space);
            QTest::keyClick(plan->findChild<QPushButton*>("teamPrepare"), Qt::Key_Space);
        });
        draft->openTeam();
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("!src/cart/"), kTimeoutMs);
        QVERIFY(before.contains("src/cart/") && !before.contains("!src/cart/"));
        QVERIFY2(minimum <= 660, qPrintable(QString::number(minimum)));
        QVERIFY2(draft->minimumSizeHint().width() <= 660, qPrintable(QString::number(draft->minimumSizeHint().width())));
        QVERIFY(staged.contains("Prices") && staged.contains("Cart"));
        QVERIFY(!preview->toPlainText().contains("In scope\nsrc/cart/"));
        QVERIFY(draft->findChild<QComboBox*>("handoffRecipient")->currentIndex() < 0);
        draft->reject();
    }

    void workflowFromTheToolbarRecordsAnActualPaste() {
        Window w;
        QVERIFY(!w.window.findChild<je::AgentWorkflows*>());
        startAgent(w, "workflow-recipient");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        const je::WorkflowDefinition plan{.id = "panel-paste", .name = "Panel paste", .steps = {
            {.id = "cart", .goal = "Change cart",
             .task = je::WorkflowHandoff{.scope = {"billing.py"}, .criteria = {{"one", "Cart condition"}}}}}};
        je::WorkflowLibrary library{je::configDirectory()};
        const auto saved = library.current(plan.id);
        QVERIFY(library.save(plan, saved.revision).isEmpty());
        w.find<QToolButton>("agentWorkflows")->click();
        auto* board = w.window.findChild<je::AgentWorkflows*>();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QVERIFY(board && draft && board->isVisible());
        auto* use = board->findChild<QPushButton*>("workflowUse");
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        use->click();
        auto* session = board->findChild<je::WorkflowSession*>();
        auto* primary = board->findChild<QPushButton*>("workflowPrimary");
        QVERIFY(!session->active());
        QTimer consent;
        connect(&consent, &QTimer::timeout, board, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                consent.stop();
                box->button(QMessageBox::Ok)->click();
            }
        });
        consent.start(10);
        primary->click();
        QTRY_VERIFY_WITH_TIMEOUT(session->active() && primary->isEnabled(), kTimeoutMs);
        QCOMPARE(session->run().workflow, plan.id);
        QTimer::singleShot(0, board, [] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "workflowChooseStage") return;
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        primary->click();
        QTRY_VERIFY_WITH_TIMEOUT(draft->isVisible(), kTimeoutMs);
        QVERIFY(session->run().attempts.isEmpty());
        draft->findChild<QComboBox*>("handoffRecipient")->setCurrentIndex(0);
        QSignalSpy delivered(draft, &je::AgentHandoffDialog::pasted);
        auto* paste = draft->findChild<QPushButton*>("handoffCheckpoint");
        QTRY_VERIFY(paste->isEnabled());
        const auto log = w.root + "/workflow-recipient.bin";
        QVERIFY(read(log).isEmpty());
        paste->click();
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 1, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(!session->busy() && !session->run().pending(), kTimeoutMs);
        QCOMPARE(session->run().attempts.size(), 1);
        const auto& attempt = session->run().attempts.first();
        QCOMPARE(attempt.step, QString("cart"));
        QCOMPARE(attempt.result.outcome, je::WorkflowOutcome::Pasted);
        QVERIFY(attempt.result.receipt > 0);
        QTRY_VERIFY_WITH_TIMEOUT(read(log).contains("Cart condition"), kTimeoutMs);
        QCOMPARE(read(log).count("Cart condition"), 1);
        QVERIFY(!read(log).endsWith('\r'));
        QVERIFY(!board->findChild<QPushButton*>("workflowAccept")->isEnabled());
    }

    void workflowRequiresALivePermitForOnePaste() {
        Window w;
        startAgent(w, "assigned");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QVERIFY(draft);
        draft->reject();
        je::WorkflowLink workflow(draft, nullptr);
        const je::WorkflowDefinition plan{.id = "team", .name = "Team", .steps = {
            {.id = "cart", .goal = "Change cart", .task = je::WorkflowHandoff{.scope = {"billing.py"}, .criteria = {{"one", "Cart condition"}}}},
            {.id = "test", .goal = "Test cart", .task = je::WorkflowHandoff{.role = je::PartRole::Test, .scope = {"test.py"},
                                                                           .criteria = {{"two", "Test condition"}}}}}};
        QVERIFY(workflow.stage(plan, {"cart", "test"}, {}).isEmpty());
        je::WorkflowSnapshot sample;
        workflow.sample(draft, [&](auto value) { sample = value; });
        QTRY_VERIFY_WITH_TIMEOUT(!sample.tree.isEmpty(), kTimeoutMs);
        QVERIFY(!workflow.evidence("cart", sample).gaps.isEmpty());
        QVERIFY(workflow.prepare("cart", sample.tree).isEmpty());
        auto* recipient = draft->findChild<QComboBox*>("handoffRecipient");
        auto* paste = draft->findChild<QPushButton*>("handoffCheckpoint");
        QSignalSpy delivered(draft, &je::AgentHandoffDialog::pasted);
        int attempts = 0;
        QList<int> results;
        je::WorkflowLink::Resume proceed;
        workflow.reserve = [&](const QString& step, const QString& tree, auto resume) {
            QCOMPARE(step, QString("cart"));
            QCOMPARE(tree, sample.tree);
            ++attempts;
            proceed = std::move(resume);
        };
        auto permit = [&] {
            auto result = std::make_shared<je::WorkflowDelivery>();
            result->tree = sample.tree;
            result->current = [] { return true; };
            result->finished = [&](int receipt) { results << receipt; };
            return result;
        };
        recipient->setCurrentIndex(0);
        paste->click();
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(attempts, 1, kTimeoutMs);
        QVERIFY(read(w.root + "/assigned.bin").isEmpty());
        draft->reject();
        proceed(permit());
        QCOMPARE(results, QList<int>{0});
        QVERIFY(read(w.root + "/assigned.bin").isEmpty());
        QVERIFY(workflow.prepare("cart", sample.tree).isEmpty());
        recipient->setCurrentIndex(0);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(attempts, 2, kTimeoutMs);
        proceed(permit());
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 1, kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, kTimeoutMs);
        QVERIFY(results.last() > 0);
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/assigned.bin").contains("Cart condition"), kTimeoutMs);
        const auto bytes = read(w.root + "/assigned.bin");
        QVERIFY(!bytes.contains("Test condition"));
        QVERIFY(!bytes.endsWith('\r'));
        QCOMPARE(workflow.evidence("cart", sample).receipts, QList<int>{results.last()});
        QVERIFY(!workflow.evidence("cart", sample).gaps.isEmpty());
        QVERIFY(workflow.evidence("test", sample).receipts.isEmpty());
        QVERIFY(workflow.canRetire());
        workflow.retire();
        QVERIFY(!workflow.hasStage());
    }

    void returningGapsIsOptInAndBoundToTheAssignedAgent() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        auto* original = startAgent(w, "original");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        auto* target = draft->findChild<QComboBox*>("handoffRecipient");
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        QSignalSpy delivered(draft, &je::AgentHandoffDialog::pasted);
        prepareAssignment(draft);
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("Original"), kTimeoutMs);
        target->setCurrentIndex(0);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 1, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/original.bin").contains("Check cart"), kTimeoutMs);
        const auto before = read(w.root + "/original.bin");
        startAgent(w, "unrelated");
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->agents().size(), 2, kTimeoutMs);
        draft->edit();
        auto* status = draft->findChild<QLabel*>("handoffStatusMessage");
        askForGaps(draft, w.root + "/revised.py");
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("Evidence changed"), kTimeoutMs);
        QVERIFY(preview->toPlainText().isEmpty());
        QCOMPARE(delivered.size(), 1);
        askForGaps(draft);
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("Please fix"), kTimeoutMs);
        QVERIFY(!paste->isEnabled());
        QCOMPARE(target->count(), 1);
        QCOMPARE(target->currentIndex(), -1);
        QVERIFY(target->itemText(0).endsWith(original->name()));
        QVERIFY(!preview->toPlainText().contains("Check cart"));
        auto* items = draft->findChild<QListWidget*>("handoffItems");
        QVERIFY(items->count() >= 2);
        for (int i = 0; i < items->count(); ++i) QCOMPARE(items->item(i)->checkState(), Qt::Unchecked);
        items->item(1)->setCheckState(Qt::Checked);
        QVERIFY(!paste->isEnabled());
        target->setCurrentIndex(0);
        QVERIFY(paste->isEnabled());
        QVERIFY(preview->toPlainText().contains("No local test cases"));
        QVERIFY(!preview->toPlainText().contains("Check cart"));
        QCOMPARE(read(w.root + "/original.bin"), before);
        QVERIFY(read(w.root + "/unrelated.bin").isEmpty());
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 2, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/original.bin").contains("No local test cases"), kTimeoutMs);
        QVERIFY(read(w.root + "/unrelated.bin").isEmpty());
    }

    void pastedScopeUpdatesRequireTheOriginalRecipient() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        auto* original = startAgent(w, "prices");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        auto* target = draft->findChild<QComboBox*>("handoffRecipient");
        QSignalSpy delivered(draft, &je::AgentHandoffDialog::pasted);
        QTimer::singleShot(0, draft, [draft] {
            draft->findChild<QPlainTextEdit*>("handoffScope")->setPlainText("src/\nsrc/cart/");
            draft->findChild<QLineEdit*>("handoffCondition")->setText("Cart total");
            draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        draft->findChild<QPushButton*>("handoffTerms")->click();
        onDialog(draft, "teamName", [](QDialog* plan) {
            addPart(plan, "Prices", {0, 2});
            addPart(plan, "Cart", {1, 2});
            plan->findChild<QComboBox*>("teamParts")->setCurrentIndex(0);
            plan->findChild<QPushButton*>("teamPrepare")->click();
        });
        draft->openTeam();
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("Prices"), kTimeoutMs);
        QCOMPARE(target->count(), 1);
        target->setCurrentIndex(0);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 1, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/prices.bin").contains("Cart total"), kTimeoutMs);
        const auto first = read(w.root + "/prices.bin");
        QVERIFY(first.contains("src/") && !first.contains("!src/cart/"));
        startAgent(w, "cart");
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->agents().size(), 2, kTimeoutMs);
        onDialog(draft, "teamName", [draft](QDialog* plan) {
            onDialog(draft, "scopeIssues", [](QDialog* scopes) {
                scopes->findChild<QComboBox*>("scopeAction")->setCurrentIndex(2);
                scopes->findChild<QPushButton*>("scopeApply")->click();
                scopes->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
            plan->findChild<QPushButton*>("teamScopes")->click();
            plan->findChild<QPushButton*>("teamScopeUpdate")->click();
        });
        draft->openTeam();
        QTRY_VERIFY_WITH_TIMEOUT(draft->findChild<QPlainTextEdit*>("handoffPreview")->toPlainText().contains("!src/cart/"), kTimeoutMs);
        QVERIFY(draft->teamSummary().contains("Scope update needed"));
        QCOMPARE(read(w.root + "/prices.bin"), first);
        QCOMPARE(target->count(), 2);
        QCOMPARE(target->currentIndex(), -1);
        const int valid = target->itemText(0).endsWith(original->name()) ? 0 : 1;
        target->setCurrentIndex(1 - valid);
        QVERIFY(!paste->isEnabled());
        target->setCurrentIndex(valid);
        QTRY_VERIFY_WITH_TIMEOUT(paste->isEnabled(), kTimeoutMs);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 2, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/prices.bin").contains("!src/cart/"), kTimeoutMs);
        QVERIFY(read(w.root + "/cart.bin").isEmpty());
        QVERIFY(!draft->teamSummary().contains("Scope update needed"));
        for (const auto& issue : draft->collaborationIssues()) {
            QVERIFY(issue.kind != je::CollaborationKind::Scope);
        }
    }

    void sixthPasteAndTakeoverRespectPinnedLinks() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        auto* agent = startAgent(w, "original");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        auto* target = draft->findChild<QComboBox*>("handoffRecipient");
        auto* recent = draft->findChild<QComboBox*>("handoffHistory");
        QSignalSpy delivered(draft, &je::AgentHandoffDialog::pasted);
        prepareAssignment(draft);
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("Original"), kTimeoutMs);
        QCOMPARE(target->currentIndex(), -1);
        target->setCurrentIndex(0);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 1, kTimeoutMs);
        for (int n = 2; n <= 6; ++n) {
            draft->edit();
            draft->findChild<QPlainTextEdit*>("handoffGoal")->setPlainText(QString("New %1").arg(n));
            paste->click();
            QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), n, kTimeoutMs);
        }
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/original.bin").contains("New 6"), kTimeoutMs);
        QCOMPARE(recent->count(), 5);
        QCOMPARE(recent->itemData(4).toInt(), 2);
        QCOMPARE(draft->candidates(agent->name()).size(), 6);
        draft->edit();
        onDialog(draft, "teamName", [](QDialog* plan) { plan->findChild<QPushButton*>("teamOpen")->click(); });
        draft->openTeam();
        QTRY_COMPARE_WITH_TIMEOUT(recent->currentIndex(), -1, kTimeoutMs);
        QVERIFY(recent->placeholderText().contains("#1"));
        acceptPlanRelease(QMessageBox::Cancel);
        QVERIFY(!draft->canCloseTransfer());
        QCOMPARE(draft->candidates(agent->name()).size(), 6);
        QSignalSpy updates(draft, &je::AgentHandoffDialog::receiptsChanged);
        offerReassignment(draft, "Mine", true, true);
        QTRY_VERIFY_WITH_TIMEOUT(!updates.isEmpty(), kTimeoutMs);
        QVERIFY(draft->teamSummary().contains("Original"));
        offerReassignment(draft, "Mine", true, false);
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("Mine"), kTimeoutMs);
        QCOMPARE(draft->candidates(agent->name()).size(), 5);
        QCOMPARE(recent->currentData().toInt(), 6);
        QCOMPARE(delivered.size(), 6);
        draft->reject();
    }

    void replacementRequiresFreshVersionAndSuccessfulPaste() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        auto* first = startAgent(w, "old");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        auto* target = draft->findChild<QComboBox*>("handoffRecipient");
        auto* status = draft->findChild<QLabel*>("handoffStatusMessage");
        QSignalSpy delivered(draft, &je::AgentHandoffDialog::pasted);
        prepareAssignment(draft);
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("Original"), kTimeoutMs);
        target->setCurrentIndex(target->findText(first->name(), Qt::MatchEndsWith));
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(delivered.size(), 1, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/old.bin").contains("Check cart"), kTimeoutMs);
        auto* next = startAgent(w, "new");
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->agents().size(), 2, kTimeoutMs);
        draft->edit();
        offerReassignment(draft, "New owner", false, false);
        QTRY_COMPARE_WITH_TIMEOUT(target->count(), 1, kTimeoutMs);
        QVERIFY(target->itemText(0).endsWith(next->name()));
        QVERIFY(draft->teamSummary().contains("Original"));
        target->setCurrentIndex(0);
        write(w.root + "/changed.py", "pass\n");
        paste->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("Version changed"), kTimeoutMs);
        QVERIFY(read(w.root + "/new.bin").isEmpty());
        QVERIFY(draft->teamSummary().contains("Original"));
        draft->findChild<QPushButton*>("handoffClear")->click();
        offerReassignment(draft, "New owner", false, false);
        QTRY_COMPARE_WITH_TIMEOUT(target->count(), 1, kTimeoutMs);
        draft->invalidateTeamReview();
        target->setCurrentIndex(0);
        QVERIFY2(paste->isEnabled(), qPrintable(status->text()));
        paste->click();
        paste->click();
        QTRY_VERIFY_WITH_TIMEOUT(delivered.size() == 2 || draft->findChild<QPushButton*>("handoffClear")->isEnabled(), kTimeoutMs);
        QVERIFY2(delivered.size() == 2, qPrintable(status->text()));
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/new.bin").contains("Check cart"), kTimeoutMs);
        QVERIFY(draft->teamSummary().contains("New owner"));
        QCOMPARE(draft->candidates(first->name()).size(), 1);
        QCOMPARE(draft->candidates(next->name()).size(), 1);
        onDialog(draft, "teamName", [](QDialog* plan) {
            acceptPlanRelease(QMessageBox::Yes);
            plan->findChild<QPushButton*>("teamEnd")->click();
        });
        draft->openTeam();
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().isEmpty(), kTimeoutMs);
        draft->reject();
    }

    void postedTestsSurviveSixthPasteUntilPlanEnds() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        Window w;
        write(w.root + "/pytest.ini", "[pytest]\n");
        write(w.root + "/test_price.py", "def test_cart(): assert False\n");
        auto* agent = startAgent(w, "tester");
        auto* tests = w.window.findChild<je::TestsPanel*>();
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_price.py";
        tests->run("price", je::buildRunCommand(config, w.root, python, QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!tests->isRunning() && !w.agents->agents().isEmpty(), kTimeoutMs);
        const auto run = tests->session(0);
        QVERIFY(run && tests->canHandoff(run->id));
        emit tests->draftRequested(run->id, run->cases);
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QVERIFY(draft);
        onDialog(draft, "teamName", [](QDialog* plan) {
            addPart(plan, "Cart", {0});
            plan->findChild<QPushButton*>("teamPrepare")->click();
        });
        draft->openTeam();
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("Cart"), kTimeoutMs);
        draft->findChild<QComboBox*>("handoffRecipient")->setCurrentIndex(0);
        draft->findChild<QPushButton*>("handoffCheckpoint")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!draft->isVisible() && !tests->handoffTargets(1).isEmpty(), kTimeoutMs);
        for (int n = 2; n <= 6; ++n) {
            draft->edit();
            const auto note = QString("Other %1").arg(n);
            draft->findChild<QPlainTextEdit*>("handoffGoal")->setPlainText(note);
            draft->findChild<QPushButton*>("handoffPaste")->click();
            QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/tester.bin").endsWith(je::terminalPasteBytes(note, true)), kTimeoutMs);
        }
        QCOMPARE(tests->handoffTargets(1), QStringList{"test_price.py::test_cart"});
        write(w.root + "/test_price.py", "def test_cart(): pass\n");
        onDialog(draft, "teamName", [](QDialog* plan) { plan->findChild<QPushButton*>("teamTests")->click(); });
        draft->openTeam();
        auto* rerun = tests->findChild<QToolButton*>("rerunHandoff");
        QTRY_VERIFY_WITH_TIMEOUT(!draft->isVisible() && rerun->isEnabled(), kTimeoutMs);
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(tests->handoffSummary(1).contains("Samples match"), kTimeoutMs);
        onDialog(draft, "teamName", [](QDialog* plan) {
            acceptPlanRelease(QMessageBox::Yes);
            plan->findChild<QPushButton*>("teamEnd")->click();
        });
        draft->openTeam();
        QTRY_VERIFY_WITH_TIMEOUT(tests->handoffTargets(1).isEmpty(), kTimeoutMs);
        QVERIFY(tests->handoffSummary(1).isEmpty());
        QCOMPARE(draft->candidates(agent->name()).size(), 5);
        draft->reject();
    }

    void pendingIssuesStaySeparateFromAgentApprovals() {
        Window w;
        using Group = je::CollaborationKind;
        QList<je::CollaborationIssue> rows{{Group::Reply, "a", "Earlier", {{0, "A"}}, 1},
                                          {Group::Reply, "b", "Shared", {{0, "A"}, {1, "B"}, {2, "C"}}, 2},
                                          {Group::Ready, "c", "Unblocked", {{3, "D"}}, 3}};
        rows[1].targets.insert(1, "b/1");
        QString key;
        w.panel->setCollaboration([&] { return rows; }, [&](const QString& id) { key = id; });
        auto* tabs = w.find<QTabWidget>("agentPages");
        auto* pending = w.find<QListWidget>("agentPending");
        tabs->setCurrentWidget(pending->parentWidget());
        const auto count = pending->count();
        auto* issues = w.find<QTreeWidget>("collaborationIssues");
        QTRY_COMPARE_WITH_TIMEOUT(issues->topLevelItemCount(), 2, kTimeoutMs);
        auto* replies = issues->topLevelItem(0);
        QCOMPARE(replies->childCount(), 2);
        QCOMPARE(replies->child(0)->text(0), QString("Shared"));
        QCOMPARE(replies->child(0)->childCount(), 3);
        emit issues->itemActivated(replies->child(0)->child(2), 0);
        QCOMPARE(key, QString("b"));
        replies->child(0)->setExpanded(true);
        issues->setCurrentItem(replies->child(0)->child(1));
        emit issues->itemActivated(issues->currentItem(), 0);
        QCOMPARE(key, QString("b/1"));
        w.find<QComboBox>("collaborationOrder")->setCurrentIndex(1);
        QCOMPARE(issues->topLevelItem(0)->child(0)->text(0), QString("Earlier"));
        QCOMPARE(issues->currentItem(), issues->topLevelItem(0)->child(1)->child(1));
        rows.removeAt(0);
        w.panel->refreshHandoffs();
        QCOMPARE(issues->topLevelItem(0)->childCount(), 1);
        QCOMPARE(pending->count(), count);
        w.panel->setCollaboration({}, {});
    }

    void splitDraftSurvivesCancelledPreparation() {
        Window w;
        auto* comments = w.window.findChild<je::ReviewCommentStore*>();
        comments->add({.path = "one.py", .line = 1, .text = "first item"});
        comments->add({.path = "two.py", .line = 1, .text = "second item"});
        QTRY_COMPARE_WITH_TIMEOUT(comments->openCount(), 2, kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        draft->addComments({1, 2});
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        auto* plan = draft->findChild<QPushButton*>("handoffTeam");
        const auto original = preview->toPlainText();
        QTimer timer;
        int step = 0;
        connect(&timer, &QTimer::timeout, draft, [&] {
            auto* name = draft->findChild<QLineEdit*>("teamName");
            if (!name || !name->isVisible()) {
                return;
            }
            auto* items = draft->findChild<QTreeWidget*>("teamItems");
            if (++step <= 2) {
                for (int i = 0; i < 2; ++i) {
                    name->setText(QString("Part %1").arg(i));
                    draft->findChild<QPushButton*>("teamAdd")->click();
                    items->topLevelItem(i)->setCheckState(0, Qt::Checked);
                }
            }
            if (step == 1) {
                qobject_cast<QDialog*>(name->window())->reject();
            } else {
                draft->findChild<QPushButton*>("teamPrepare")->click();
            }
        });
        timer.start(20);
        plan->click();
        QTRY_COMPARE_WITH_TIMEOUT(step, 1, kTimeoutMs);
        QCOMPARE(preview->toPlainText(), original);
        plan->click();
        QTRY_COMPARE_WITH_TIMEOUT(step, 2, kTimeoutMs);
        QVERIFY(preview->toPlainText().contains("second item"));
        QVERIFY(!preview->toPlainText().contains("first item"));
        draft->findChild<QPushButton*>("handoffClear")->click();
        plan->click();
        QTRY_COMPARE_WITH_TIMEOUT(step, 3, kTimeoutMs);
        QVERIFY(preview->toPlainText().contains("first item"));
        QVERIFY(!preview->toPlainText().contains("second item"));
        draft->reject();
    }

    void sequenceDraftAndReplyRequireTheOriginalCriterion() {
        Window w;
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode()) QSKIP("requires pytest");
        const auto path = w.root + "/incoming.json";
        const je::HandoffPackage source{.id = "dispatch", .items = {
            {.id = "1", .kind = je::PackageItem::Criterion, .text = "same order"},
            {.id = "2", .kind = je::PackageItem::Criterion, .text = "other work"}}};
        write(path, je::encodePackage(source));
        write(w.root + "/test_one.py", "def test_secret(): pass\n");
        write(w.root + "/.gitignore", ".pytest_cache/\n__pycache__/\n");
        auto* tests = w.window.findChild<je::TestsPanel*>();
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_one.py";
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("PYTEST_DISABLE_PLUGIN_AUTOLOAD", "1");
        tests->run("Tests", je::buildRunCommand(config, w.root, python, env));
        QTRY_VERIFY_WITH_TIMEOUT(!tests->isRunning(), kTimeoutMs);
        auto* runs = tests->sequences();
        QVERIFY(!runs->reports().isEmpty());
        const je::SequencePlan plan{{"test_one.py::test_secret"}, 0};
        const je::SequencePackage file{"sequence1", je::reference(source), "1", {{{"T1"}, 0}}};
        const je::SequenceLink link{file.source, file.criterion, je::reference(file), 0, file.orders.first(), plan, plan};
        QVERIFY(runs->run(runs->reports().first(), plan, link));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
        QCOMPARE(runs->history().size(), 1);
        const auto sample = runs->history().first();
        QCOMPARE(sample.trial.status(), je::TrialStatus::Passed);
        QVERIFY(runs->observations(file.source, "2").isEmpty());
        QVERIFY(runs->observations({"dispatch", "wrong"}, "1").isEmpty());
        checkTrialDraft(w, sample, path, source);
    }

    void questionSelectsReplyIndependentlyFromTheStep() {
        Window w;
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        draft->openTransfer();
        auto* tabs = draft->findChild<QTabWidget*>("handoffTransferTabs");
        tabs->setCurrentIndex(tabs->count() - 1);
        const je::HandoffPackage task{.id = "dispatch", .items = {
            {.id = "1", .kind = je::PackageItem::Criterion, .text = "refund"}}};
        chooseJson(draft, "replyOriginal", w.root + "/task.json", je::encodePackage(task));
        for (const QString name : {QString("first"), QString("second")}) {
            je::ReplySheet sheet{.id = name, .source = je::reference(task), .items = {
                {.id = "1", .state = je::ReplyState::Changed, .observation = name + " observed"}}};
            chooseJson(draft, "replyOpen", w.root + u'/' + name + ".json", je::encodeReply(sheet));
        }
        auto* rows = draft->findChild<QTreeWidget*>("replyRows");
        QCOMPARE(rows->topLevelItemCount(), 2);
        rows->setCurrentItem(rows->topLevelItem(0));
        auto* actions = draft->findChild<QComboBox*>("replyActions");
        actions->setCurrentIndex(actions->count() - 1);
        QString expected;
        QTimer::singleShot(0, draft, [&] {
            auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!modal) return;
            auto* side = modal->findChild<QComboBox*>("sequenceReplySide");
            auto* right = modal->findChild<QComboBox*>("sequenceClaimB");
            if (!side || !right || side->count() != 2) return modal->reject();
            expected = right->currentText();
            side->setCurrentIndex(1);
            modal->findChild<QSpinBox*>("sequenceQuestionStep")->setValue(2);
            modal->findChild<QPushButton*>("sequenceAsk")->click();
        });
        draft->findChild<QPushButton*>("replyApply")->click();
        const auto question = draft->findChild<QLineEdit*>("replyQuestion")->text();
        if (!question.isEmpty()) {
            acceptPlanRelease(QMessageBox::Discard);
            actions->setCurrentIndex(actions->findText("Clear list"));
            draft->findChild<QPushButton*>("replyApply")->click();
        }
        QVERIFY(!expected.isEmpty());
        QVERIFY(question.startsWith(expected));
        QVERIFY(question.contains("Step 2") && question.contains("earlier steps"));
        QVERIFY(!question.contains("observed"));
        draft->findChild<QPushButton*>("packageClose")->click();
        draft->reject();
    }

    void replyOnlyIncludesItemsAnsweredHere() {
        Window w;
        const auto path = w.root + "/incoming.json";
        const je::HandoffPackage source{.id = "dispatch", .items = {
            {.id = "1", .kind = je::PackageItem::Criterion, .text = "secret note"},
            {.id = "2", .kind = je::PackageItem::Criterion, .text = "other work"}}};
        write(path, je::encodePackage(source));
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        je::HandoffTransfer transfer(draft);
        transfer.open();
        auto* keep = draft->findChild<QPushButton*>("packageKeep");
        auto* incoming = draft->findChild<QListWidget*>("packageItems");
        transfer.readFile(path);
        QTRY_COMPARE_WITH_TIMEOUT(incoming->count(), 2, kTimeoutMs);
        incoming->item(0)->setCheckState(Qt::Checked);
        incoming->item(1)->setCheckState(Qt::Checked);
        keep->click();
        auto* inbox = draft->findChild<QListWidget*>("packageInbox");
        QCOMPARE(inbox->count(), 2);
        inbox->setCurrentRow(0);
        QByteArray preview;
        QTimer::singleShot(0, draft, [&] {
            auto* state = draft->findChild<QComboBox*>("replyState");
            state->setCurrentIndex(3);
            QTest::keyClicks(draft->findChild<QLineEdit*>("replyNote"), "which limit?");
            preview = draft->findChild<QPlainTextEdit*>("replyPreview")->toPlainText().toUtf8();
            qobject_cast<QDialog*>(state->window())->reject();
        });
        draft->findChild<QPushButton*>("packageReply")->click();
        const auto result = je::decodeReply(preview);
        QVERIFY2(result.sheet, qPrintable(result.error));
        QCOMPARE(result.sheet->items.size(), 1);
        QCOMPARE(result.sheet->source, je::reference(source));
        QCOMPARE(result.sheet->items.first().state, je::ReplyState::Clarify);
        QCOMPARE(result.sheet->items.first().note, "which limit?");
        QVERIFY(!preview.contains("secret note"));
        QVERIFY(!preview.contains("other work"));
        qobject_cast<QDialog*>(inbox->window())->reject();
        draft->reject();
    }

    void unansweredQuestionCanBePrepared() {
        Window w;
        write(w.root + "/refund.py", "cap = 100\n");
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QTimer::singleShot(0, draft, [draft] {
            auto* question = draft->findChild<QLineEdit*>("clarificationText");
            question->setText("What is the cap?");
            draft->findChild<QPushButton*>("clarificationPrepare")->click();
        });
        draft->findChild<QPushButton*>("handoffQuestions")->click();
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("What is the cap?"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(draft->findChild<QPushButton*>("handoffCopy")->isEnabled(), kTimeoutMs);
        QVERIFY(draft->teamSummary().contains("What is the cap?"));
        draft->reject();
    }

    void inboxReopensOnlyTheCurrentQuestionRevision() {
        Window w;
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        onDialog(draft, "clarificationText", [](QDialog* editor) {
            editor->findChild<QLineEdit*>("clarificationText")->setText("How much?");
            editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        draft->findChild<QPushButton*>("handoffQuestions")->click();
        draft->reject();
        const auto first = draft->collaborationIssues();
        QCOMPARE(first.size(), 1);
        QCOMPARE(first.first().kind, je::CollaborationKind::Reply);
        onDialog(draft, "clarificationText", [](QDialog* editor) {
            editor->findChild<QLineEdit*>("clarificationText")->setText("How much in JPY?");
            editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        draft->openCollaborationIssue(first.first().key);
        draft->reject();
        const auto revised = draft->collaborationIssues();
        QCOMPARE(revised.size(), 1);
        QCOMPARE(revised.first().title, QString("How much in JPY?"));
        QVERIFY(revised.first().key != first.first().key);
        draft->openCollaborationIssue(first.first().key);
        QVERIFY(!draft->isVisible());
        onDialog(draft, "clarificationAnswer", [](QDialog* editor) {
            editor->findChild<QLineEdit*>("clarificationAnswer")->setText("100");
            editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        draft->openCollaborationIssue(revised.first().key);
        draft->reject();
        QVERIFY(draft->collaborationIssues().isEmpty());
    }

    void shareOnlySelectedChangeFields() {
        QDialog parent;
        je::HandoffTeam team;
        team.source.items.append({je::HandoffItem::Kind::Criterion, "criterion", "Private requirement"});
        team.accepted.details[0] = {"unchanged", "old result"};
        QTimer::singleShot(0, &parent, [&] {
            auto* list = parent.findChild<QListWidget*>();
            auto* preview = parent.findChild<QPlainTextEdit*>();
            const bool empty = preview->toPlainText().isEmpty();
            const int count = list->count();
            if (count) {
                list->item(count - 1)->setCheckState(Qt::Checked);
            }
            const QString text = preview->toPlainText();
            parent.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
            QVERIFY(empty);
            QCOMPARE(count, 3);
            QCOMPARE(text, QStringLiteral("#1 + new result"));
        });
        je::shareChangedItems(&parent, team, {{0, {"unchanged", "private note", "new result"}}});
    }

    void impactRelinkingPreviewsOneCriterionAndRequiresConfirmation() {
        QDialog parent;
        je::HandoffTeam team;
        team.source.items = {{je::HandoffItem::Kind::Criterion, "check", "Refund"},
                             {je::HandoffItem::Kind::Criterion, "check", "Pricing"}};
        je::IntegrationReport report;
        report.destination = "integration";
        report.tree = "initial";
        report.base = "base";
        report.leftTree = "left";
        report.rightTree = "right";
        report.roots[0].path = "A";
        report.roots[1].path = "B";
        report.roots[2].path = report.destination;
        report.items = {{.path = "refund.py", .source = "A", .baseStart = 4, .baseCount = 1, .targetStart = 3, .targetCount = 1,
                         .status = je::IntegrationStatus::Missing, .sourceBlob = "from", .sourceMode = "100644",
                         .destinationBlob = "previous", .destinationMode = "100644"}};
        const auto old = je::changeRef(report, report.items.first());
        team.checks[0].links = team.checks[1].links = {old};
        team.checks[0].integration = true;
        report.tree = "saved";
        report.items.first().destinationBlob = "new";
        report.items.first().targetStart = 8;
        const auto next = je::changeRef(report, report.items.first());
        je::RerunSelection plan;
        const auto preview = [&](bool current, bool save) {
            bool offered = false;
            bool switched = false;
            QString trace;
            QTimer::singleShot(0, &parent, [&] {
                auto* tabs = parent.findChild<QTabWidget*>();
                tabs->setCurrentIndex(1);
                auto* table = parent.findChild<QTreeWidget*>("impactChanges");
                auto* button = parent.findChild<QPushButton*>("impactRelink");
                table->setCurrentItem(table->topLevelItem(1));
                trace = parent.findChild<QPlainTextEdit*>("impactTrace")->toPlainText();
                if (button && button->isVisible() && button->isEnabled()) {
                    offered = true;
                    QTest::keyClick(button, Qt::Key_Space);
                    switched = table->topLevelItem(0)->checkState(0) == Qt::Checked
                        && table->topLevelItem(1)->checkState(0) == Qt::Unchecked
                        && table->topLevelItem(0)->text(2).contains("Refund")
                        && !table->topLevelItem(1)->text(2).contains("Refund")
                        && table->topLevelItem(1)->text(2).contains("Pricing");
                }
                parent.findChild<QDialogButtonBox*>()->button(save ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)->click();
            });
            QCOMPARE(je::reviewImpact(&parent, team, 0, &report, nullptr, {}, plan, current), save);
            QCOMPARE(offered, current);
            QCOMPARE(switched, current);
            if (current) QVERIFY(trace.contains("initial") && trace.contains("saved") && trace.contains("refund.py"));
        };
        preview(false, false);
        preview(true, false);
        QCOMPARE(team.checks.value(0).links, QList<je::ChangeRef>{old});
        preview(true, true);
        QCOMPARE(team.checks.value(0).links, QList<je::ChangeRef>{next});
        QCOMPARE(team.checks.value(1).links, QList<je::ChangeRef>{old});
        QVERIFY(!je::satisfiesChanges(report, team.checks.value(0).links));
        QVERIFY(!team.accepted.time.isValid());
    }

    void changedLinksSkipReviewedRangesAndKeepManualOnesVisible() {
        QDialog parent;
        je::HandoffTeam team;
        team.source.items = {{je::HandoffItem::Kind::Criterion, "check", "Refund"}};
        je::IntegrationReport report;
        report.destination = "integration";
        report.tree = "before";
        report.base = "base";
        report.leftTree = "left";
        report.rightTree = "right";
        for (int i = 0; i < 3; ++i) {
            report.items.append(je::IntegrationItem{.path = "refund.py", .source = "A", .baseStart = i * 4, .baseCount = 1,
                .targetStart = i * 4, .targetCount = 1, .status = je::IntegrationStatus::Same, .sourceBlob = "from",
                .sourceMode = "100644", .destinationBlob = "before", .destinationMode = "100644"});
            team.checks[0].links.append(je::changeRef(report, report.items.last()));
        }
        const auto before = team.checks.value(0).links;
        report.tree = "after";
        for (auto& item : report.items) item.destinationBlob = "after";
        report.items.last().status = je::IntegrationStatus::Unknown;
        bool navigated = false;
        bool manual = false;
        QTimer::singleShot(0, &parent, [&] {
            auto* table = parent.findChild<QTreeWidget*>("impactChanges");
            auto* next = parent.findChild<QPushButton*>("impactNextLink");
            auto* use = parent.findChild<QPushButton*>("impactRelink");
            auto* dialog = qobject_cast<QDialog*>(table->window());
            if (!table->isVisible() || !next || !next->isVisible()) return dialog->reject();
            QTest::keyClick(next, Qt::Key_Space);
            navigated = table->currentItem() == table->topLevelItem(4);
            QTest::keyClick(use, Qt::Key_Space);
            navigated &= next->text().contains("2") && table->topLevelItem(1)->checkState(0) == Qt::Checked;
            QTest::keyClick(next, Qt::Key_Space);
            QTest::keyClick(next, Qt::Key_Space);
            const auto trace = parent.findChild<QPlainTextEdit*>("impactTrace")->toPlainText();
            manual = table->currentItem() == table->topLevelItem(5) && !use->isVisible() && trace.contains("manually");
            QTest::keyClick(next, Qt::Key_Space);
            navigated &= table->currentItem() == table->topLevelItem(3);
            dialog->reject();
        });
        je::RerunSelection plan;
        QVERIFY(!je::reviewImpact(&parent, team, 0, &report, nullptr, {}, plan, true, je::ImpactPage::Changes));
        QVERIFY(navigated && manual);
        QCOMPARE(team.checks.value(0).links, before);
    }

    void reopeningReorderedChangesPreservesTheEvidence() {
        QDialog parent;
        je::HandoffTeam team;
        team.source.items = {{je::HandoffItem::Kind::Criterion, "check", "Refund"}};
        je::IntegrationReport report;
        report.tree = "saved";
        report.items = {{.path = "a.py", .source = "A", .status = je::IntegrationStatus::Same},
                        {.path = "b.py", .source = "B", .status = je::IntegrationStatus::Same}};
        const QList<je::ChangeRef> links{je::changeRef(report, report.items.last()), je::changeRef(report, report.items.first())};
        team.checks[0].links = links;
        team.checks[0].integration = true;
        bool unchanged = false;
        QTimer::singleShot(0, &parent, [&] {
            auto* table = parent.findChild<QTreeWidget*>("impactChanges");
            auto* first = table->topLevelItem(1);
            first->setCheckState(0, Qt::Unchecked);
            first->setCheckState(0, Qt::Checked);
            const auto trace = parent.findChild<QPlainTextEdit*>("impactTrace")->toPlainText();
            unchanged = !trace.contains("Preview only");
            parent.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        je::RerunSelection plan;
        QVERIFY(je::reviewImpact(&parent, team, 0, &report, nullptr, {}, plan, true));
        QCOMPARE(team.checks.value(0).links, links);
        QVERIFY(unchanged);
    }

    void impactSelectionStaysWithItsCondition() {
        QDialog parent;
        je::HandoffTeam team;
        team.source.items.append({je::HandoffItem::Kind::Criterion, "criterion", "Bound refund"});
        team.source.items.append({je::HandoffItem::Kind::Criterion, "criterion", "Render report"});
        QVERIFY(team.add("Pricing", je::PartRole::Fix));
        QVERIFY(team.add("Report", je::PartRole::Test));
        team.assign(0, 0, true);
        team.assign(1, 1, true);
        team.waitFor(1, 0, true);
        je::IntegrationReport report;
        report.tree = "current";
        report.items = {{.path = "refund.py", .status = je::IntegrationStatus::Same},
                        {.path = "report.py", .status = je::IntegrationStatus::Missing}};
        je::RerunSelection plan;
        QTimer::singleShot(0, &parent, [&] {
            auto* changes = parent.findChild<QTreeWidget*>("impactChanges");
            const int paths = parent.findChild<QTreeWidget*>("impactPaths")->topLevelItemCount();
            changes->topLevelItem(0)->setCheckState(0, Qt::Checked);
            parent.findChild<QCheckBox*>("impactReopen")->setChecked(true);
            parent.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            QCOMPARE(paths, 2);
        });
        QVERIFY(je::reviewImpact(&parent, team, 0, &report, nullptr, {}, plan));
        const auto first = team.checks.value(0);
        QVERIFY(first.reopen && first.integration);
        QVERIFY(je::satisfiesChanges(report, first.links));
        QVERIFY(!je::satisfiesChanges(report, team.checks.value(1).links));
        QVERIFY(!team.checks.value(1).reopen);
        team.checks[0].orders = {{77, 79}};
        QString impact;
        QString unassigned;
        QTimer::singleShot(0, &parent, [&] {
            auto* changes = parent.findChild<QTreeWidget*>("impactChanges");
            changes->setCurrentItem(changes->topLevelItem(0));
            if (auto* trace = parent.findChild<QPlainTextEdit*>("impactTrace")) {
                impact = trace->toPlainText();
                changes->setCurrentItem(changes->topLevelItem(1));
                unassigned = trace->toPlainText();
            }
            parent.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
        });
        QVERIFY(!je::reviewImpact(&parent, team, 0, &report, nullptr, {}, plan));
        QVERIFY2(impact.contains("Bound refund") && impact.contains("Report") && impact.contains("#77"), qPrintable(impact));
        QVERIFY(unassigned.contains("Unassigned"));
        team.checks[0].orders.clear();
        report.tree = "later";
        QTimer::singleShot(0, &parent, [&] {
            auto* changes = parent.findChild<QTreeWidget*>("impactChanges");
            const int count = changes->topLevelItemCount();
            parent.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
            QCOMPARE(count, 3);
        });
        QVERIFY(!je::reviewImpact(&parent, team, 0, &report, nullptr, {}, plan));
        QCOMPARE(team.checks.value(0), first);
        QVERIFY(!je::satisfiesChanges(report, first.links));
    }

    void integrationNeedsCurrentConfirmation_data() {
        QTest::addColumn<bool>("editRequirements");
        QTest::newRow("accept") << false;
        QTest::newRow("revise requirements") << true;
    }

    void integrationNeedsCurrentConfirmation() {
        QFETCH(bool, editRequirements);
        Window w;
        write(w.root + "/one.py", "one = 1\n");
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        planSelfCheck(draft);
        QTRY_VERIFY_WITH_TIMEOUT(draft->teamSummary().contains("My check"), kTimeoutMs);
        auto* check = draft->findChild<QPushButton*>("handoffIntegration");
        QVERIFY(check->isEnabled());
        auto* status = draft->findChild<QLabel*>("handoffStatusMessage");
        saveIntegration(draft, je::HandoffDecision::Accepted, [draft](QDialog*) {
            // 初次寫入的通知可能在確認視窗開啟後才送達。
            // The first write's notification may arrive while the confirmation dialog is open.
            draft->invalidateTeamReview();
        });
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("Recorded") || status->text().contains("Evidence changed"), kTimeoutMs);
        QVERIFY2(status->text().contains("Recorded"), qPrintable(status->text()));

        const auto decision = editRequirements ? je::HandoffDecision::Revise : je::HandoffDecision::Accepted;
        saveIntegration(draft, decision, [&](QDialog* dialog) {
            if (editRequirements) {
                auto* row = dialog->findChild<QTreeWidget*>("integrationRows")->topLevelItem(0);
                row->setCheckState(kReproductionColumn, Qt::Checked);
            }
            write(w.root + "/one.py", "one = 2\n");
        });
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("Evidence changed"), kTimeoutMs);

        bool reopened = false;
        onDialog(draft, "integrationChoice", [&](QDialog* dialog) {
            chooseDecision(dialog, je::HandoffDecision::Accepted);
            auto* row = dialog->findChild<QTreeWidget*>("integrationRows")->topLevelItem(0);
            const bool enabled = dialog->findChild<QPushButton*>("integrationSave")->isEnabled();
            const auto required = row->checkState(kReproductionColumn);
            dialog->reject();
            reopened = true;
            QVERIFY(!enabled);
            QCOMPARE(required, Qt::Unchecked);
        });
        check->click();
        QTRY_VERIFY_WITH_TIMEOUT(reopened, kTimeoutMs);
        draft->reject();
    }

    void scopeConditionsAndExpiredStops() {
        Window w;
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QTimer::singleShot(0, draft, [draft] {
            auto* rules = draft->findChild<QPlainTextEdit*>("handoffScope");
            auto* ok = draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            rules->setPlainText("../secret");
            const bool blocked = !ok->isEnabled();
            rules->setPlainText("src/\n!src/generated.py");
            draft->findChild<QLineEdit*>("handoffCondition")->setText("Round once only");
            ok->click();
            QVERIFY(blocked);
        });
        draft->findChild<QPushButton*>("handoffTerms")->click();
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        QVERIFY(preview->toPlainText().contains("!src/generated.py"));
        QVERIFY(preview->toPlainText().contains("Round once only"));
        draft->findChild<QPushButton*>("handoffClear")->click();
        draft->addDebugStop("amount = 42", [] { return true; });
        QVERIFY(preview->toPlainText().contains("amount = 42"));
        draft->expireDebugStop(false);
        QVERIFY(!draft->findChild<QPushButton*>("handoffCopy")->isEnabled());
        draft->expireDebugStop(true);
        QVERIFY(preview->toPlainText().isEmpty());
        draft->reject();
    }

    void acceptanceRequiresTheReviewedVersion() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        write(w.root + "/agent.py", kAgentScript);
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent; parent = parent->parentWidget()) {
            parent->show();
        }
        terminals->openCommand({python, w.root + "/agent.py"}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty(), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        draft->findChild<QPlainTextEdit*>("handoffGoal")->setPlainText("Fix it");
        draft->findChild<QPushButton*>("handoffCheckpoint")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!draft->isVisible() && !read(w.root + "/got.bin").isEmpty(), kTimeoutMs);
        auto* queue = w.window.findChild<je::CheckpointQueue*>();
        auto tree = std::make_shared<QString>();
        queue->run(draft, [tree](const je::CheckpointStore& store, const QString&) {
            QString error;
            *tree = je::snapshotTree(store, &error);
        }, [draft, tree] { draft->inspected(1, *tree, 0, 0, 0); });
        draft->edit();
        QTimer timer;
        int shown = 0;
        bool allowed = false;
        connect(&timer, &QTimer::timeout, draft, [&] {
            auto* save = draft->findChild<QPushButton*>("handoffSaveDecision");
            if (!save || !save->isVisible()) {
                return;
            }
            ++shown;
            draft->findChild<QComboBox*>("handoffDecision")->setCurrentIndex(2);
            allowed = save->isEnabled();
            if (shown == 1 && allowed) {
                save->click();
            } else {
                draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
            }
        });
        timer.start(20);
        auto* assess = draft->findChild<QPushButton*>("handoffAssess");
        assess->click();
        QTRY_COMPARE_WITH_TIMEOUT(shown, 1, kTimeoutMs);
        QVERIFY(allowed);
        auto* status = draft->findChild<QLabel*>("handoffStatusMessage");
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("Recorded"), kTimeoutMs);
        write(w.root + "/new.py", "pass\n");
        assess->click();
        QTRY_COMPARE_WITH_TIMEOUT(shown, 2, kTimeoutMs);
        QVERIFY(!allowed);
        draft->reject();
    }

    void cancelledDraftStaysInItsProject() {
        QTemporaryDir other;
        Window w;
        QApplication::clipboard()->setText("unchanged");
        w.find<QToolButton>("agentHandoff")->click();
        QPointer draft = w.window.findChild<je::AgentHandoffDialog*>();
        QVERIFY(draft && draft->isVisible());
        auto* comments = w.window.findChild<je::ReviewCommentStore*>();
        comments->add({.path = "one.py", .line = 5, .text = "external text", .source = "PR"});
        comments->add({.path = "two.py", .line = 1, .text = "internal text"});
        QTRY_COMPARE_WITH_TIMEOUT(comments->openCount(), 2, kTimeoutMs);
        draft->addComments({1, 2, 1});
        auto* items = draft->findChild<QListWidget*>("handoffItems");
        QCOMPARE(items->count(), 2);
        items->item(1)->setCheckState(Qt::Unchecked);
        auto* goal = draft->findChild<QPlainTextEdit*>("handoffGoal");
        goal->setPlainText("Check limits");
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        QVERIFY(preview->toPlainText().contains(je::othersWroteThis()));
        QVERIFY(!preview->toPlainText().contains("internal text"));
        draft->reject();
        QCOMPARE(QApplication::clipboard()->text(), QString("unchanged"));
        w.find<QToolButton>("agentHandoff")->click();
        QCOMPARE(goal->toPlainText(), QString("Check limits"));
        draft->findChild<QPushButton*>("handoffCopy")->click();
        QCOMPARE(QApplication::clipboard()->text(), preview->toPlainText());
        w.window.openProject(other.path());
        QTRY_VERIFY(!draft);
        w.find<QToolButton>("agentHandoff")->click();
        QCOMPARE(w.window.findChild<QPlainTextEdit*>("handoffPreview")->toPlainText(), QString());
        QVERIFY(!w.window.findChild<QPushButton*>("handoffReview")->isEnabled());
    }

    void checkBeforePastingAndReviewElsewhere() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        const QString script = w.root + "/agent.py";
        write(script, kAgentScript);
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent; parent = parent->parentWidget()) {
            parent->show();
        }
        auto* first = terminals->openCommand({python, script}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && w.agents->canReceive(w.agents->agents().first()), kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        auto* goal = draft->findChild<QPlainTextEdit*>("handoffGoal");
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        auto* snapshot = draft->findChild<QPushButton*>("handoffCheckpoint");
        auto* targets = draft->findChild<QComboBox*>("handoffRecipient");
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        const QString got = w.root + "/got.bin";
        QVERIFY(targets->currentText().contains(first->name()));
        goal->setPlainText("Fix this");
        QVERIFY(snapshot->isEnabled());
        snapshot->click();
        draft->reject();
        draft->edit();
        QSignalSpy pasted(draft, &je::AgentHandoffDialog::pasted);
        snapshot->click();
        QTRY_COMPARE_WITH_TIMEOUT(pasted.size(), 1, kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(read(got), QByteArray("\x1b[200~Fix this\x1b[201~"), kTimeoutMs);
        QVERIFY(goal->toPlainText().isEmpty());
        write(w.root + "/changed.py", "pass");
        draft->edit();
        draft->findChild<QPushButton*>("handoffReview")->click();
        QCOMPARE(targets->count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("changed.py"), kTimeoutMs);
        QVERIFY(preview->toPlainText().contains("Not verified"));
        QVERIFY(!preview->toPlainText().contains("Fix this"));
        QVERIFY(!preview->toPlainText().contains("agent.py"));
        QVERIFY(!paste->isEnabled());
        draft->reject();
        const QString secondScript = w.root + "/second.py";
        write(secondScript, QByteArray(kAgentScript).replace("got.bin", "second.bin"));
        auto* second = terminals->openCommand({python, secondScript}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->agents().size(), 2, kTimeoutMs);
        draft->edit();
        QCOMPARE(targets->count(), 1);
        QVERIFY(targets->currentText().contains(second->name()));
        QVERIFY(paste->isEnabled());
        paste->click();
        draft->reject();
        QTest::qWait(200);
        QVERIFY(read(w.root + "/second.bin").isEmpty());
        draft->edit();
        const auto expected = je::terminalPasteBytes(preview->toPlainText(), true);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(read(w.root + "/second.bin"), expected, kTimeoutMs);
        QCOMPARE(pasted.size(), 2);
        QCOMPARE(read(got), QByteArray("\x1b[200~Fix this\x1b[201~"));
        draft->edit();
        auto* recent = draft->findChild<QComboBox*>("handoffHistory");
        QCOMPARE(recent->count(), 2);
        QCOMPARE(recent->currentData().toInt(), 2);
        goal->setPlainText("keep these edits");
        draft->findChild<QPushButton*>("handoffOriginal")->click();
        QCOMPARE(recent->currentData().toInt(), 1);
        QCOMPARE(preview->toPlainText(), QString("keep these edits"));
        draft->reject();
        auto* menu = w.find<QToolButton>("agentRecent")->menu();
        emit menu->aboutToShow();
        QCOMPARE(menu->actions().size(), 2);
        menu->actions().last()->menu()->actions().last()->trigger();
        auto* review = w.window.findChild<je::ReviewPanel*>();
        QVERIFY(review);
        QTRY_VERIFY_WITH_TIMEOUT(review->review().request.handoffTime.isValid(), kTimeoutMs);
    }

    void returningAfterTheOriginalAgentLeavesRequiresAChoice() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent; parent = parent->parentWidget()) {
            parent->show();
        }
        write(w.root + "/first.py", kAgentScript);
        auto* first = terminals->openCommand({python, w.root + "/first.py"}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        auto* comments = w.window.findChild<je::ReviewCommentStore*>();
        comments->add({.path = "one.py", .line = 1, .text = "reopened"});
        comments->add({.path = "one.py", .line = 2, .text = "deleted"});
        QTRY_VERIFY_WITH_TIMEOUT(!w.agents->agents().isEmpty() && comments->openCount() == 2, kTimeoutMs);
        w.find<QToolButton>("agentHandoff")->click();
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        draft->addComments({1, 2});
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        paste->click();
        QTRY_VERIFY_WITH_TIMEOUT(!draft->isVisible() && !read(w.root + "/got.bin").isEmpty(), kTimeoutMs);
        terminals->closeTerminalNamed(first->name());
        write(w.root + "/second.py", QByteArray(kAgentScript).replace("got.bin", "second.bin"));
        auto* second = terminals->openCommand({python, w.root + "/second.py"}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QTRY_VERIFY_WITH_TIMEOUT(w.agents->agents().size() == 1 && w.agents->agents().first().terminal == second->name(), kTimeoutMs);
        comments->remove(2);
        comments->setHandled(1, true);
        draft->edit();
        QVERIFY(draft->findChild<QLabel*>("handoffResult")->text().contains("no longer available"));
        auto* follow = draft->findChild<QPushButton*>("handoffReturn");
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        follow->click();
        QVERIFY(preview->toPlainText().isEmpty());
        comments->setHandled(1, false);
        follow->click();
        QVERIFY(preview->toPlainText().contains("reopened"));
        QVERIFY(!preview->toPlainText().contains("deleted"));
        auto* recipient = draft->findChild<QComboBox*>("handoffRecipient");
        QCOMPARE(recipient->count(), 1);
        QCOMPARE(recipient->currentIndex(), -1);
        QVERIFY(!paste->isEnabled());
        recipient->setCurrentIndex(0);
        QVERIFY(paste->isEnabled());
        draft->reject();
        QVERIFY(read(w.root + "/second.bin").isEmpty());
    }

    void returnOnlyOpenCommentsAndConfirmedFailures() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        Window w;
        write(w.root + "/pytest.ini", "[pytest]\n");
        write(w.root + "/test_cost.py", "def test_low(): assert False\ndef test_high(): assert False\n");
        write(w.root + "/agent.py", kAgentScript);
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent; parent = parent->parentWidget()) {
            parent->show();
        }
        auto* agent = terminals->openCommand({python, w.root + "/agent.py"}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        auto* comments = w.window.findChild<je::ReviewCommentStore*>();
        comments->add({.path = "test_cost.py", .line = 1, .text = "low comment"});
        comments->add({.path = "test_cost.py", .line = 2, .text = "high comment"});
        auto* tests = w.window.findChild<je::TestsPanel*>();
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_cost.py";
        tests->run("limits", je::buildRunCommand(config, w.root, python, QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!tests->isRunning() && !w.agents->agents().isEmpty() && comments->openCount() == 2, kTimeoutMs);
        const auto run = tests->session(0);
        QVERIFY(run && tests->canHandoff(run->id));
        emit tests->draftRequested(run->id, run->cases);
        auto* draft = w.window.findChild<je::AgentHandoffDialog*>();
        QVERIFY(draft);
        draft->addComments({1, 2});
        QTimer::singleShot(0, draft, [draft] {
            auto* evidence = draft->findChild<QComboBox*>("handoffEvidence");
            evidence->setCurrentIndex(evidence->findText("#1 ", Qt::MatchStartsWith));
            draft->findChild<QLineEdit*>("handoffCondition")->setText("Verify low limit");
            draft->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        draft->findChild<QPushButton*>("handoffTerms")->click();
        QVERIFY(draft->findChild<QPlainTextEdit*>("handoffPreview")->toPlainText().contains("Verify low limit"));
        auto* paste = draft->findChild<QPushButton*>("handoffPaste");
        paste->click();
        QTRY_VERIFY_WITH_TIMEOUT(!draft->isVisible() && !read(w.root + "/got.bin").isEmpty(), kTimeoutMs);
        draft->edit();
        draft->openTransfer();
        auto* outgoing = draft->findChild<QTreeWidget*>("packageExportItems");
        QTRY_VERIFY_WITH_TIMEOUT(outgoing && outgoing->topLevelItemCount() >= 2, kTimeoutMs);
        auto* output = draft->findChild<QPlainTextEdit*>("packageOutput");
        auto* first = outgoing->topLevelItem(0);
        first->setCheckState(0, Qt::Checked);
        QVERIFY(output->toPlainText().contains("test_cost.py"));
        QVERIFY(!output->toPlainText().contains("low comment"));
        first->setCheckState(1, Qt::Checked);
        QVERIFY(output->toPlainText().contains("low comment"));
        QVERIFY(!output->toPlainText().contains("high comment"));
        qobject_cast<QDialog*>(outgoing->window())->reject();
        draft->reject();
        for (int number = 2; number <= 5; ++number) {
            draft->edit();
            const auto note = QString("task %1").arg(number);
            draft->findChild<QPlainTextEdit*>("handoffGoal")->setPlainText(note);
            paste->click();
            QTRY_VERIFY_WITH_TIMEOUT(!draft->isVisible() && read(w.root + "/got.bin").endsWith(je::terminalPasteBytes(note, true)), kTimeoutMs);
        }
        draft->edit();
        draft->findChild<QComboBox*>("handoffHistory")->setCurrentIndex(4);
        draft->reject();
        comments->setHandled(1, true);
        write(w.root + "/test_cost.py", "def test_low(): pass\ndef test_high(): assert False\n");
        tests->findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(tests->handoffSummary(1).contains("Samples match"), kTimeoutMs);
        const auto before = read(w.root + "/got.bin");
        draft->edit();
        draft->findChild<QPushButton*>("handoffReturn")->click();
        auto* preview = draft->findChild<QPlainTextEdit*>("handoffPreview");
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("test_high"), kTimeoutMs);
        QVERIFY(preview->toPlainText().contains("high comment"));
        QVERIFY(!preview->toPlainText().contains("low comment"));
        QVERIFY(!preview->toPlainText().contains("Verify low limit"));
        QVERIFY(!preview->toPlainText().contains("test_low"));
        QVERIFY(draft->findChild<QComboBox*>("handoffRecipient")->currentText().contains(agent->name()));
        write(w.root + "/another.py", "pass\n");
        paste->click();
        QTRY_VERIFY_WITH_TIMEOUT(tests->handoffSummary(1).contains("Files changed"), kTimeoutMs);
        QVERIFY(draft->isVisible() && !paste->isEnabled());
        QCOMPARE(read(w.root + "/got.bin"), before);
        draft->findChild<QPushButton*>("handoffClear")->click();
        draft->findChild<QPushButton*>("handoffReturn")->click();
        QTRY_VERIFY_WITH_TIMEOUT(paste->isEnabled(), kTimeoutMs);
        const auto expected = before + je::terminalPasteBytes(preview->toPlainText(), true);
        paste->click();
        QTRY_COMPARE_WITH_TIMEOUT(read(w.root + "/got.bin"), expected, kTimeoutMs);
        tests->findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(tests->handoffSummary(6).contains("1 failed"), kTimeoutMs);
        QVERIFY(tests->handoffSummary(1).isEmpty());
        QCOMPARE(tests->session(0)->cases.size(), 1);
    }

    void anAgentIsToldWhatToDo() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        QVERIFY(w.panel != nullptr && w.panel->isVisible());
        auto* list = w.find<QListWidget>("agentList");
        auto* message = w.find<QLineEdit>("agentMessage");
        QVERIFY(w.row(w.root) == nullptr);
        QVERIFY(!message->isEnabled());
        write(w.root + "/agent.py", kAgentScript);
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        // 看得見時才會啟動程式 / The program starts once its terminal can be seen.
        for (QWidget* parent = terminals; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        je::TerminalWidget* terminal = terminals->openCommand({python, w.root + "/agent.py"}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QVERIFY(terminal != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(w.text(w.root).startsWith("Fix the total is working"), kTimeoutMs);
        QVERIFY(list->isVisible());
        list->setCurrentItem(w.row(w.root));
        QTRY_VERIFY(message->isEnabled());
        // 貼上的範圍之後才有 Enter / The Enter comes after the end of the paste.
        message->setText("  now run the tests ");
        QTest::keyClick(message, Qt::Key_Return);
        QVERIFY(message->text().isEmpty());
        const QString got = w.root + "/got.bin";
        QTRY_COMPARE_WITH_TIMEOUT(read(got), QByteArray("\x1b[200~now run the tests\x1b[201~\r"), kTimeoutMs);
        QVERIFY(QFile::remove(got));
        w.find<QToolButton>("agentInterrupt")->click();
        QTRY_COMPARE_WITH_TIMEOUT(read(got), QByteArray("\x1b"), kTimeoutMs);
        w.find<QToolButton>("agentShow")->click();
        QCOMPARE(terminals->currentTerminal(), terminal);
        QVERIFY(terminals->isVisible());
        // 等核准時送出的文字會被當成回答 / Text sent while it waits for approval would pass for the answer.
        const QByteArray asks = QStringLiteral(R"({"session_id":"s1","cwd":"%1","hook_event_name":"PermissionRequest","tool_name":"Bash"})").arg(w.root).toUtf8();
        QVERIFY(je::recordAgentEvent(w.agents->folder(), asks, "Codex", terminal->name()));
        QTRY_VERIFY(!w.agents->agents().isEmpty() && w.agents->agents().first().reportsItself());
        QTRY_VERIFY(!message->isEnabled());
        QCOMPARE(message->placeholderText(), QString("Answer it in its terminal first"));
    }

    void folderLabelsDistinguishRootsFromMissingPaths() {
        Window w;
        const auto now = QDateTime::currentDateTimeUtc();
        const auto save = [&](const QString& name, const QString& folder, int number) {
            return je::saveTerminalAgent(w.agents->folder(), {{}, name, folder, je::agentTerminalName(number), Phase::Working, {}, now});
        };
        QVERIFY(save("Trailing", w.root + "/api/", 711));
        QVERIFY(save("Drive", "C:/", 712));
        QVERIFY(save("Root", "/", 713));
        QVERIFY(save("Missing", {}, 714));
        auto* list = w.find<QListWidget>("agentList");
        const auto label = [list](const QString& name) {
            const auto matches = list->findItems(name + " is working\n", Qt::MatchStartsWith);
            return matches.isEmpty() ? QString() : matches.first()->text().section(u'\n', 1, 1).section(u',', 0, 0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(!label("Missing").isEmpty(), kTimeoutMs);
        QCOMPARE(label("Trailing"), QString("api"));
        QCOMPARE(label("Drive"), QDir::toNativeSeparators("C:/"));
        QCOMPARE(label("Root"), QString("/"));
        QCOMPARE(label("Missing"), QString("Folder unavailable"));
    }

    void agentsElsewhereAreShownButNotControlled() {
        Window w;
        QTRY_VERIFY(QDir(w.agents->folder()).exists());
        QTest::qWait(300);
        QTemporaryDir other;
        for (const QString& folder : {other.path(), w.root}) {
            const QByteArray works = QStringLiteral(R"({"session_id":"%2","cwd":"%1","hook_event_name":"UserPromptSubmit"})").arg(folder, QFileInfo(folder).fileName()).toUtf8();
            QVERIFY(je::recordAgentEvent(w.agents->folder(), works, "Claude Code", {}));
        }
        auto* list = w.find<QListWidget>("agentList");
        QTRY_VERIFY_WITH_TIMEOUT(w.row(w.root) != nullptr && w.row(other.path()) != nullptr, kTimeoutMs);
        // 這個專案的在前 / This project's come first.
        QCOMPARE(list->row(w.row(w.root)), 0);
        list->setCurrentRow(0);
        QVERIFY(w.find<QToolButton>("agentReview")->isEnabled());
        for (const char* name : {"agentShow", "agentInterrupt", "agentSend"}) {
            QVERIFY(!w.find<QToolButton>(name)->isEnabled());
        }
        QVERIFY(!w.find<QLineEdit>("agentMessage")->isEnabled());
    }

    void reviewingOneTurnLeavesTheOtherPending() {
        Window w;
        const auto now = QDateTime::currentDateTimeUtc();
        for (int number : {701, 702}) {
            QVERIFY(je::saveTerminalAgent(w.agents->folder(), {{}, "Same", w.root, je::agentTerminalName(number), Phase::Done, "Ready", now}));
        }
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->needYou().size(), 2, kTimeoutMs);
        const auto pending = w.agents->needYou();
        emit w.panel->reviewRequested(pending.first());
        QTRY_VERIFY(w.agents->isSeen(pending.first()));
        QVERIFY(!w.agents->isSeen(pending.last()));
        const auto remaining = w.agents->needYou();
        QCOMPARE(remaining.size(), 1);
        QCOMPARE(remaining.first().turn(), pending.last().turn());
        auto* review = w.window.findChild<je::ReviewPanel*>();
        QVERIFY(review && review->isVisible());
    }

    void aStaleReviewCannotClearANewerTurn() {
        Window w;
        je::AgentSession turn{{}, "Same", w.root, je::agentTerminalName(707), Phase::Done, "First", QDateTime::currentDateTimeUtc().addSecs(-1)};
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), turn));
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->needYou().size(), 1, kTimeoutMs);
        const auto first = w.agents->needYou().first();
        turn.since = turn.since.addSecs(1);
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), turn));
        emit w.panel->reviewRequested(first);
        bool checked = false;
        w.agents->refreshThen([&checked] { checked = true; });
        QTRY_VERIFY(checked);
        QVERIFY(!w.agents->isSeen(first));
        QCOMPARE(w.agents->needYou().size(), 1);
        QCOMPARE(w.agents->needYou().first().turn(), turn.turn());
        auto* review = w.window.findChild<je::ReviewPanel*>();
        QVERIFY(!review || !review->isVisible());
    }

    void pendingTurnsFollowTheShortcutQueue() {
        Window w;
        QTemporaryDir other;
        auto* pages = w.find<QTabWidget>("agentPages");
        auto* list = w.find<QListWidget>("agentPending");
        QVERIFY(list != nullptr);
        pages->setCurrentWidget(list->parentWidget());
        const auto now = QDateTime::currentDateTimeUtc();
        const QString folder = w.agents->folder();
        const QString terminal = je::agentTerminalName(701);
        QVERIFY(je::saveTerminalAgent(folder, {{}, "First", w.root, terminal, Phase::Done, "Ready", now.addSecs(-600)}));
        QVERIFY(je::saveTerminalAgent(folder, {{}, "Second", other.path(), je::agentTerminalName(702), Phase::Waiting, "Allow edit?", now.addSecs(-300)}));
        QVERIFY(je::saveTerminalAgent(folder, {{}, "Busy", w.root, je::agentTerminalName(703), Phase::Working, {}, now}));
        const QByteArray external = QStringLiteral(R"({"session_id":"outside","cwd":"%1","hook_event_name":"PermissionRequest"})").arg(w.root).toUtf8();
        QVERIFY(je::recordAgentEvent(folder, external, "Outside", {}));
        QTRY_COMPARE_WITH_TIMEOUT(w.agents->everywhere().size(), 4, kTimeoutMs);
        QTRY_COMPARE(list->count(), 2);
        const auto pending = w.agents->needYou();
        QCOMPARE(pending.size(), 2);
        for (int row = 0; row < list->count(); ++row) {
            QCOMPARE(list->item(row)->data(Qt::UserRole).toString(), pending.at(row).turn());
        }
        QVERIFY(list->item(0)->text().contains("Second needs you"));
        QVERIFY(list->item(0)->text().contains("Allow edit?"));
        QVERIFY(list->item(0)->text().contains(QFileInfo(other.path()).fileName()));
        QVERIFY(list->item(1)->text().contains("First is done"));
        QVERIFY(!w.agents->isSeen(pending.last()));
        w.agents->markSeen(pending);
        QTRY_COMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().contains("Second"));
        QVERIFY(je::saveTerminalAgent(folder, {{}, "First", w.root, terminal, Phase::Done, "New round", now}));
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 2, kTimeoutMs);
        QVERIFY(list->item(1)->text().contains("New round"));
        w.agents->forget(terminal);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, kTimeoutMs);
    }

    void filtersAndLaterLeaveTheGlobalQueueAlone() {
        Window w;
        QTemporaryDir other;
        auto* list = w.find<QListWidget>("agentPending");
        w.find<QTabWidget>("agentPages")->setCurrentWidget(list->parentWidget());
        const auto now = QDateTime::currentDateTimeUtc();
        je::AgentSession done{{}, "Same", w.root, je::agentTerminalName(711), Phase::Done, "Ready", now};
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), done));
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), {{}, "Same", other.path(), je::agentTerminalName(712), Phase::Waiting, "Allow?", now}));
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 2, kTimeoutMs);
        auto* project = w.find<QComboBox>("pendingProject");
        auto* hidden = w.find<QLabel>("pendingHidden");
        auto* later = w.find<QToolButton>("pendingLater");
        auto* restore = w.find<QToolButton>("pendingRestore");
        QVERIFY(project && hidden && later && restore);
        project->setCurrentIndex(1);
        QCOMPARE(list->count(), 1);
        QVERIFY(hidden->isVisible() && hidden->text().contains("1"));
        list->setCurrentRow(0);
        later->click();
        QCOMPARE(list->count(), 0);
        project->setCurrentIndex(0);
        QCOMPARE(list->count(), 1);
        list->setCurrentRow(0);
        QVERIFY(!later->isEnabled());
        QCOMPARE(w.agents->needYou().size(), 2);
        QCOMPARE(w.agents->needYou().first().phase, Phase::Waiting);
        QVERIFY(!w.agents->isSeen(done));
        emit restore->menu()->aboutToShow();
        QVERIFY(!restore->menu()->actions().isEmpty());
        restore->menu()->actions().first()->trigger();
        QCOMPARE(list->count(), 2);
        list->setCurrentRow(1);
        later->click();
        QCOMPARE(list->count(), 1);
        done.since = now.addSecs(1);
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), done));
        QTRY_COMPARE(list->count(), 2);
        QVERIFY(!restore->isEnabled());
        auto* reason = w.find<QComboBox>("pendingReason");
        auto* group = w.find<QComboBox>("pendingGroup");
        QVERIFY(reason && group);
        reason->setCurrentIndex(1);
        QCOMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().contains("Allow?"));
        reason->setCurrentIndex(0);
        group->setCurrentIndex(3);
        QVERIFY(list->item(0)->text().startsWith("Same\n"));
        list->setCurrentRow(1);
        later->click();
        w.panel->setProject(other.path());
        QCOMPARE(group->currentIndex(), 0);
        QCOMPARE(list->count(), 2);
    }

    void handoffLinksBelongToOneLocalTurn() {
        Window w;
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent; parent = parent->parentWidget()) {
            parent->show();
        }
        auto* terminal = terminals->openCommand({QStringLiteral(JEDITOR_FAKE_AGENT)}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QVERIFY(terminal);
        QTRY_VERIFY_WITH_TIMEOUT(terminal->processId() > 0, kTimeoutMs);
        auto* list = w.find<QListWidget>("agentPending");
        w.find<QTabWidget>("agentPages")->setCurrentWidget(list->parentWidget());
        const QString name = terminal->name();
        je::AgentSession done{{}, "Same", w.root, name, Phase::Done, "Ready", QDateTime::currentDateTimeUtc()};
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), done));
        w.panel->setHandoffLookup([name](const QString& id) {
            return id == name ? QList<QPair<int, QString>>{{3, "#3 · two open"}} : QList<QPair<int, QString>>{};
        });
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, kTimeoutMs);
        list->setCurrentRow(0);
        auto* links = w.find<QToolButton>("pendingLink");
        auto* tests = w.find<QToolButton>("pendingTests");
        QVERIFY(links && tests);
        QTRY_VERIFY(links->isEnabled());
        QVERIFY(!tests->isEnabled());
        emit links->menu()->aboutToShow();
        QVERIFY(!links->menu()->actions().isEmpty());
        auto* candidate = links->menu()->actions().first();
        candidate->trigger();
        QTRY_VERIFY(list->count() == 1 && list->item(0)->text().contains("two open"));
        QSignalSpy opened(w.panel, &je::AgentPanel::handoffActivated);
        tests->click();
        QTRY_COMPARE(opened.size(), 1);
        QCOMPARE(opened.first().at(1).toInt(), 3);
        QVERIFY(opened.first().at(2).toBool());
        done.since = done.since.addSecs(1);
        QVERIFY(je::saveTerminalAgent(w.agents->folder(), done));
        QTRY_VERIFY(list->count() == 1 && list->item(0)->data(Qt::UserRole).toString() == done.turn());
        candidate->trigger();
        list->setCurrentRow(0);
        QVERIFY(!tests->isEnabled());
        QVERIFY(!list->item(0)->text().contains("two open"));
    }

    void openingPendingTurnsInAnotherWindow_data() {
        QTest::addColumn<Qt::Key>("key");
        QTest::newRow("return") << Qt::Key_Return;
        QTest::newRow("enter") << Qt::Key_Enter;
    }

    void openingPendingTurnsInAnotherWindow() {
        QFETCH(Qt::Key, key);
        Window source;
        Window target;
        auto* terminals = target.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        auto* terminal = terminals->openCommand({QStringLiteral(JEDITOR_FAKE_AGENT)}, target.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QVERIFY(terminal != nullptr);
        auto* list = source.find<QListWidget>("agentPending");
        QVERIFY(list != nullptr);
        source.find<QTabWidget>("agentPages")->setCurrentWidget(list->parentWidget());
        const auto say = [&](const QString& event) {
            const QByteArray json = QStringLiteral(R"({"session_id":"agent","cwd":"%1","hook_event_name":"%2"})").arg(target.root, event).toUtf8();
            return je::recordAgentEvent(target.agents->folder(), json, "Agent", terminal->name());
        };
        QVERIFY(say("PermissionRequest"));
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(target.agents->needYou().size(), 1, kTimeoutMs);
        const QString previous = target.agents->needYou().first().turn();
        source.window.activateWindow();
        QTRY_COMPARE(QApplication::activeWindow(), &source.window);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
        QTRY_COMPARE(QApplication::focusWidget(), terminal);
        QCOMPARE(list->count(), 1);
        QVERIFY(say("UserPromptSubmit"));
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 0, kTimeoutMs);
        QVERIFY(say("Stop"));
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(!target.agents->needYou().isEmpty() && target.agents->needYou().first().phase == Phase::Done, kTimeoutMs);
        source.window.activateWindow();
        QTRY_COMPARE(QApplication::activeWindow(), &source.window);
        target.window.answer({.path = target.root, .terminal = terminal->name(), .turn = previous});
        QCOMPARE(QApplication::activeWindow(), &source.window);
        QCOMPARE(target.agents->needYou().size(), 1);
        list->setCurrentRow(0);
        QSignalSpy requested(source.panel, &je::AgentPanel::pendingRequested);
        const auto modifiers = key == Qt::Key_Enter ? Qt::KeypadModifier : Qt::NoModifier;
        QKeyEvent repeat(QEvent::KeyPress, key, modifiers, {}, true);
        QApplication::sendEvent(list, &repeat);
        QCOMPARE(requested.count(), 0);
        QTest::keyClick(list, key, modifiers);
        QCOMPARE(requested.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 0, kTimeoutMs);
        auto* review = target.window.findChild<je::ReviewPanel*>();
        QVERIFY(review != nullptr && review->isVisible());
    }

    void runningAgentsAreFoundWithTheirCost() {
        const QString config = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
        QTemporaryDir other;
        write(config + "/projects/p/s1.jsonl", claudeReply("a", other.path(), "claude-opus-5-6", 1'000'000));
        write(config + "/projects/p/s2.jsonl", claudeReply("b", other.path(), "claude-opus-5-6", 500'000));
        const QString session = config + "/sessions/1.json";
        write(session, claudeSession(QCoreApplication::applicationPid(), "s1", other.path(), "busy"));
        Window w;
        QVERIFY(w.panel != nullptr && w.panel->isVisible());
        auto* list = w.find<QListWidget>("agentList");
        QTRY_VERIFY_WITH_TIMEOUT(w.text(other.path()).startsWith("Claude Code is working"), kTimeoutMs);
        static const QRegularExpression costMemoryTitle(QStringLiteral(" · \\$20\\.00 · [\\d.,]+ [MG]iB · Fix the total$"));
        QTRY_VERIFY_WITH_TIMEOUT(costMemoryTitle.match(w.text(other.path())).hasMatch(), kTimeoutMs);
        static const QRegularExpression together(QStringLiteral("together 1\\.0 M tokens, about \\$20\\.00, [\\d.,]+ [MG]iB of memory$"));
        QVERIFY(together.match(w.find<QLabel>("agentTotal")->text()).hasMatch());
        list->setCurrentItem(w.row(other.path()));
        // 本機今天的總數包含沒有在執行的 / Today's total of this computer includes what no longer runs.
        QTRY_COMPARE_WITH_TIMEOUT(w.find<QLabel>("usageTotal")->text(), QString("1.5 M tokens, about $30.00"), kTimeoutMs);
        QVERIFY(w.find<QToolButton>("agentReview")->isEnabled());
        QVERIFY(!w.find<QToolButton>("agentInterrupt")->isEnabled());
        QVERIFY(QFile::remove(session));
        w.look();
        QTRY_VERIFY_WITH_TIMEOUT(w.row(other.path()) == nullptr, kTimeoutMs);
        QVERIFY(!w.find<QLabel>("agentTotal")->text().contains("together"));
    }

    void anAgentInAnOwnTerminalNeedsNoSetup() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Window w;
        // 沒有標題也沒有通知，只寫下自己的編號 / Neither a title nor a notification, only its own number.
        write(w.root + "/quiet.py", "import os, time\nopen('pid', 'w').write(str(os.getpid()))\ntime.sleep(600)\n");
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        je::TerminalWidget* terminal = terminals->openCommand({python, w.root + "/quiet.py"}, w.root, QProcessEnvironment::systemEnvironment(), "Agent");
        QTRY_VERIFY_WITH_TIMEOUT(!read(w.root + "/pid").isEmpty(), kTimeoutMs);
        QVERIFY(terminal->processId() > 0);
        const auto status = [&w](const QString& state) {
            write(qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/sessions/1.json", claudeSession(read(w.root + "/pid").toLongLong(), "s1", w.root, state));
            w.look();
        };
        status("idle");
        // 清單可能先選到開發者自己的代理 / The list may have selected an agent of the developer's own.
        QTRY_VERIFY_WITH_TIMEOUT(w.row(w.root) != nullptr, kTimeoutMs);
        w.find<QListWidget>("agentList")->setCurrentItem(w.row(w.root));
        auto* message = w.find<QLineEdit>("agentMessage");
        QTRY_VERIFY_WITH_TIMEOUT(message->isEnabled(), kTimeoutMs);
        QCOMPARE(message->placeholderText(), QString("Tell Claude Code what to do"));
        // 它登記自己在等核准 / It registers that it waits for approval.
        status("waiting");
        QTRY_VERIFY_WITH_TIMEOUT(!message->isEnabled(), kTimeoutMs);
        QCOMPARE(message->placeholderText(), QString("Answer it in its terminal first"));
    }

    void anEarlierConversationGoesOn() {
        const FakeProgram codex("codex");
        QTemporaryDir elsewhere;
        Window w;
        const QString folder = w.root + "/api";
        QVERIFY(QDir().mkpath(folder));
        codexConversation("one-1", folder, "Sort the list");
        codexConversation("two-2", elsewhere.path(), "Draw a chart");
        w.find<QTabWidget>("agentPages")->setCurrentIndex(1);
        auto* list = w.find<QListWidget>("conversationList");
        auto* go = w.find<QToolButton>("conversationGo");
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, kTimeoutMs);
        QVERIFY(list->item(0)->text().startsWith("Sort the list\nCodex · api · "));
        w.find<QComboBox>("conversationScope")->setCurrentIndex(1);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 2, kTimeoutMs);
        w.find<QLineEdit>("conversationFilter")->setText("codex LIST");
        QCOMPARE(list->count(), 1);
        QCOMPARE(go->text(), QString("Continue Here"));
        go->click();
        // 在對話原本的資料夾，用代理自己的指令 / In the conversation's own folder, with the agent's own command.
        QTRY_COMPARE_WITH_TIMEOUT(read(folder + "/agent-started.txt"), QByteArray("resume\none-1\n"), kTimeoutMs);
        w.find<QLineEdit>("conversationFilter")->setText("nothing like this");
        QCOMPARE(list->count(), 0);
        QVERIFY(!go->isEnabled());
    }

    void aRunningConversationIsNotStartedTwice() {
        const QString config = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
        Window w;
        write(config + "/projects/p/s1.jsonl",
              QStringLiteral(R"j({"type":"user","cwd":"%1","entrypoint":"cli","message":{"role":"user","content":"Fix it"}})j").arg(w.root).toUtf8() + '\n');
        write(config + "/sessions/1.json", claudeSession(QCoreApplication::applicationPid(), "s1", w.root, "idle"));
        w.look();
        w.find<QTabWidget>("agentPages")->setCurrentIndex(1);
        auto* list = w.find<QListWidget>("conversationList");
        auto* go = w.find<QToolButton>("conversationGo");
        QTRY_VERIFY_WITH_TIMEOUT(list->count() == 1 && list->item(0)->text().endsWith("running"), kTimeoutMs);
        QVERIFY(!go->isEnabled());
        QVERIFY(go->toolTip().startsWith("It still runs in another terminal"));
        QVERIFY(QFile::remove(config + "/sessions/1.json"));
        w.look();
        QTRY_VERIFY_WITH_TIMEOUT(go->isEnabled(), kTimeoutMs);
    }

    void aFinishedAgentRestsAndGoesOn() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        const FakeProgram claude("claude");
        const QString config = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
        Window w;
        // 終端機裡的殼層啟動了代理，也可能另外啟動了伺服器 / A shell in the terminal starts the agent, and maybe a server besides.
        write(w.root + "/shell.py", "import subprocess, sys\n"
                                    "others = [subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(600)', name]) for name in sys.argv[1:]]\n"
                                    "subprocess.run([sys.executable, '-c', \"import os, time; open('pid', 'w').write(str(os.getpid())); time.sleep(600)\"])\n");
        write(config + "/projects/p/s1.jsonl",
              QStringLiteral(R"j({"type":"user","cwd":"%1","entrypoint":"cli","message":{"role":"user","content":"Fix it"}})j").arg(w.root).toUtf8() + '\n');
        auto* terminals = w.window.findChild<je::TerminalPanel*>();
        for (QWidget* parent = terminals; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        const auto status = [&](const QString& state) {
            write(config + "/sessions/1.json", claudeSession(read(w.root + "/pid").toLongLong(), "s1", w.root, state));
            w.look();
        };
        // 面板第一次顯示時自己開了一個殼層，所以用名稱認 / The panel opened a shell of its own when it was first shown, so the name tells them apart.
        QString terminal;
        const auto start = [&](const QStringList& others) {
            QFile::remove(w.root + "/pid");
            terminal = terminals->openCommand(QStringList{python, w.root + "/shell.py"} + others, w.root, QProcessEnvironment::systemEnvironment(), "Agent")->name();
            QTRY_VERIFY_WITH_TIMEOUT(!read(w.root + "/pid").isEmpty(), kTimeoutMs);
        };
        const QString key = je::projectGroup(w.root) + "/restingAgents";
        auto* rest = w.find<QToolButton>("agentRest");
        start({"the-server"});
        status("busy");
        QTRY_VERIFY_WITH_TIMEOUT(w.row(w.root) != nullptr, kTimeoutMs);
        w.find<QListWidget>("agentList")->setCurrentItem(w.row(w.root));
        QVERIFY(w.text(w.root).contains(" MiB"));
        QVERIFY(!rest->isEnabled());
        QVERIFY(rest->toolTip().endsWith("It is not done yet."));
        status("idle");
        QTRY_VERIFY_WITH_TIMEOUT(rest->isEnabled(), kTimeoutMs);
        rest->click();
        // 伺服器會跟著結束，所以不動它 / The server would end with it, so it is left alone.
        const auto warning = [&w] {
            const auto& entries = je::NotificationCenter::of(&w.window)->log().entries();
            return std::any_of(entries.cbegin(), entries.cend(), [](const auto& entry) { return entry.title.startsWith("Claude Code cannot rest") && entry.content.endsWith("the-server"); });
        };
        QTRY_VERIFY_WITH_TIMEOUT(warning(), kTimeoutMs);
        QVERIFY(terminals->terminalNamed(terminal) != nullptr);
        terminals->closeTerminalNamed(terminal);
        QTRY_VERIFY_WITH_TIMEOUT(!je::processUse(read(w.root + "/pid").toLongLong()).started.isValid(), kTimeoutMs);
        w.look();
        QTRY_VERIFY_WITH_TIMEOUT(w.row(w.root) == nullptr, kTimeoutMs);
        start({});
        const qint64 agent = read(w.root + "/pid").toLongLong();
        status("idle");
        QTRY_VERIFY_WITH_TIMEOUT(w.row(w.root) != nullptr, kTimeoutMs);
        w.find<QListWidget>("agentList")->setCurrentItem(w.row(w.root));
        QTRY_VERIFY_WITH_TIMEOUT(rest->isEnabled(), kTimeoutMs);
        rest->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.text(w.root).startsWith("Claude Code is resting\n"), kTimeoutMs);
        QVERIFY(w.text(w.root).endsWith("Fix it"));
        QCOMPARE(w.find<QListWidget>("agentList")->findItems(QFileInfo(w.root).fileName(), Qt::MatchContains).size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!je::processUse(agent).started.isValid(), kTimeoutMs);
        QVERIFY(terminals->terminalNamed(terminal) == nullptr);
        QVERIFY(!rest->isEnabled());
        QCOMPARE(QJsonDocument::fromJson(je::openSettings()->value(key).toByteArray()).toJson(QJsonDocument::Compact), QByteArray(R"([{"agent":"Claude Code","conversation":"s1"}])"));
        auto* go = w.find<QToolButton>("agentShow");
        QCOMPARE(go->toolTip(), QString("Continue Here"));
        go->click();
        QTRY_VERIFY_WITH_TIMEOUT(read(w.root + "/agent-started.txt").startsWith("--resume\ns1\n"), kTimeoutMs);
        // 又執行起來就不再是休息中 / Once it runs again it no longer rests.
        QVERIFY(terminals->currentTerminal()->processId() > 0);
        write(config + "/sessions/1.json", claudeSession(terminals->currentTerminal()->processId(), "s1", w.root, "idle"));
        w.look();
        QTRY_VERIFY_WITH_TIMEOUT(w.text(w.root).startsWith("Claude Code is done"), kTimeoutMs);
        QVERIFY(!je::openSettings()->contains(key));
    }

    void restingAgentsAreRemembered() {
        const QString config = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
        Window w;
        write(config + "/projects/p/s1.jsonl",
              QStringLiteral(R"j({"type":"user","cwd":"%1","entrypoint":"cli","message":{"role":"user","content":"Fix it"}})j").arg(w.root).toUtf8() + '\n');
        const QString key = je::projectGroup(w.root) + "/restingAgents";
        je::openSettings()->setValue(key, R"([{"agent":"Claude Code","conversation":"s1"},{"agent":"Claude Code","conversation":"deleted"}])");
        QTemporaryDir other;
        w.window.startWith(other.path());
        QVERIFY(w.row(w.root) == nullptr);
        w.window.startWith(w.root);
        QTRY_VERIFY_WITH_TIMEOUT(w.text(w.root).startsWith("Claude Code is resting\n"), kTimeoutMs);
        w.find<QListWidget>("agentList")->setCurrentItem(w.row(w.root));
        auto* forget = w.find<QAction>("agentForget");
        QVERIFY(forget->isEnabled());
        forget->trigger();
        QVERIFY(w.row(w.root) == nullptr);
        QVERIFY(!je::openSettings()->contains(key));
    }

    void interruptedAgentsAreOfferedAgain() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        const FakeProgram claude("claude");
        const QString config = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const QString root = QDir::cleanPath(QFileInfo(dir.path()).canonicalFilePath());
        write(root + "/quiet.py", "import os, time\nopen('pid', 'w').write(str(os.getpid()))\ntime.sleep(600)\n");
        write(config + "/projects/p/s1.jsonl",
              QStringLiteral(R"j({"type":"user","cwd":"%1","entrypoint":"cli","message":{"role":"user","content":"Fix it"}})j").arg(root).toUtf8() + '\n');
        {
            je::MainWindow window;
            window.setAttribute(Qt::WA_DeleteOnClose, false);
            window.show();
            window.startWith(root);
            auto* terminals = window.findChild<je::TerminalPanel*>();
            for (QWidget* parent = terminals; parent != nullptr; parent = parent->parentWidget()) {
                parent->show();
            }
            terminals->openCommand({python, root + "/quiet.py"}, root, QProcessEnvironment::systemEnvironment(), "Agent");
            QTRY_VERIFY_WITH_TIMEOUT(!read(root + "/pid").isEmpty(), kTimeoutMs);
            write(config + "/sessions/1.json", claudeSession(read(root + "/pid").toLongLong(), "s1", root, "busy"));
            auto* watch = window.findChild<je::AgentWatch*>();
            watch->scan();
            QTRY_COMPARE_WITH_TIMEOUT(watch->agentsHere().size(), 1, kTimeoutMs);
            QVERIFY(window.close());
        }
        QVERIFY(QFile::remove(config + "/sessions/1.json"));
        // 標題沒有寫進設定 / The title is not in the settings.
        const QByteArray saved = je::openSettings()->value(je::projectGroup(root) + "/interruptedAgents").toByteArray();
        QCOMPARE(QJsonDocument::fromJson(saved).toJson(QJsonDocument::Compact), QByteArray(R"([{"agent":"Claude Code","conversation":"s1"}])"));
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        window.startWith(root);
        std::function<void()> resume;
        const auto found = [&window, &resume] {
            for (const auto& entry : je::NotificationCenter::of(&window)->log().entries()) {
                for (const je::NotificationAction& action : entry.actions) {
                    resume = action.label == "Continue Their Conversations" ? action.run : resume;
                }
            }
            return static_cast<bool>(resume);
        };
        QTRY_VERIFY_WITH_TIMEOUT(found(), kTimeoutMs);
        QVERIFY(!je::openSettings()->contains(je::projectGroup(root) + "/interruptedAgents"));
        resume();
        QTRY_VERIFY_WITH_TIMEOUT(read(root + "/agent-started.txt").startsWith("--resume\ns1\n"), kTimeoutMs);
    }

    void itStaysClosedOnceClosed() {
        {
            Window w;
            QVERIFY(w.panel != nullptr && w.panel->isVisible());
            QAction* open = menuAction(w.window, "Agents");
            QVERIFY(open != nullptr);
            auto* button = w.window.findChild<QToolButton*>("tool.agents");
            QVERIFY(button != nullptr);
            button->click();
            QVERIFY(!w.panel->isVisible());
        }
        {
            Window w;
            QVERIFY(w.panel == nullptr);
            menuAction(w.window, "Agents")->trigger();
            QVERIFY(w.window.findChild<je::AgentPanel*>()->isVisible());
        }
        Window w;
        QVERIFY(w.panel != nullptr && w.panel->isVisible());
    }

    void priceUpdatesCanBeDisabled() {
        je::GeneralSettingsPage settings;
        auto* automatic = settings.findChild<QCheckBox*>("updateApiPrices");
        QVERIFY(automatic);
        automatic->setChecked(true);
        settings.apply();
        QVERIFY(je::priceUpdatesEnabled());
        je::GeneralSettingsPage reopened;
        auto* saved = reopened.findChild<QCheckBox*>("updateApiPrices");
        QVERIFY(saved->isChecked());
        saved->setChecked(false);
        reopened.apply();
        QVERIFY(!je::priceUpdatesEnabled());
    }

    void usagePicksUpCachedPricesOffline() {
        je::openSettings()->setValue(QLatin1StringView(je::kUpdatePricesKey), false);
        QTemporaryDir config;
        QVERIFY(config.isValid());
        write(qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/projects/p/s1.jsonl", claudeReply("a", "C:/x", "claude-opus-5-6", 1'000'000));
        je::AgentUsageView usage(config.path());
        usage.show();
        auto* total = usage.findChild<QLabel*>("usageTotal");
        auto* prices = usage.findChild<QLabel*>("usagePrices");
        QTRY_VERIFY_WITH_TIMEOUT(total->text().contains("$20.00"), kTimeoutMs);
        QVERIFY(prices->text().contains("built-in"));
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QByteArray cache = QStringLiteral(R"j({"updated":"%1","catalog":{
            "anthropic":{"models":{"claude-opus-5-6":{"cost":{"input":6,"cache_read":0.3,"cache_write":7.5,"output":30}}}},
            "openai":{"models":{"gpt-5.4":{"cost":{"input":2.5,"cache_read":0.25,"output":15}}}},
            "google":{"models":{"gemini-2.5-flash":{"cost":{"input":0.3,"cache_read":0.03,"output":2.5}}}}
        }})j").arg(now.toString(Qt::ISODateWithMs)).toUtf8();
        write(config.filePath("model-prices.json"), cache);
        usage.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(total->text().contains("$30.00"), kTimeoutMs);
        QVERIFY(prices->text().contains("models.dev"));
    }

    void usageIsAddedUpAndPriced() {
        const QString log = qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/projects/p/s1.jsonl";
        Window w;
        auto* list = w.find<QTreeWidget>("usageList");
        auto* total = w.find<QLabel>("usageTotal");
        QTRY_COMPARE(total->text(), QString("No use of an agent was found on this computer."));
        QTemporaryDir other;
        const QString second = QFileInfo(log).path() + "/s2.jsonl";
        write(log, claudeReply("a", w.root, "claude-opus-5-6", 1'000'000));
        write(second, claudeReply("b", other.path(), "claude-haiku-5-5", 2'000'000));
        auto* usage = w.panel->findChild<je::AgentUsageView*>();
        usage->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(total->text(), QString("3.0 M tokens, about $21.00"), kTimeoutMs);
        QCOMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(list->topLevelItem(0)->text(0), QString("claude-haiku-5-5"));
        QCOMPARE(list->topLevelItem(1)->text(2), QString("$20.00"));
        w.find<QComboBox>("usageScope")->setCurrentIndex(1);
        QCOMPARE(total->text(), QString("1.0 M tokens, about $20.00"));
        auto* group = w.find<QComboBox>("usageGroup");
        group->setCurrentText("By agent");
        QCOMPARE(list->topLevelItem(0)->text(0), QString("Claude Code"));
        group->setCurrentText("By project");
        QCOMPARE(list->topLevelItem(0)->text(0), QFileInfo(w.root).fileName());
        // 沒有價格的模型不猜 / A model without a price is not guessed.
        w.find<QComboBox>("usageScope")->setCurrentIndex(1);
        write(log, claudeReply("a", w.root, "claude-next", 500));
        usage->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(total->text(), QString("500 tokens, price unavailable"), kTimeoutMs);
        QCOMPARE(list->topLevelItem(0)->text(2), QString("Price unavailable"));
        QVERIFY(list->topLevelItem(0)->toolTip(2).contains("500 tokens"));
        // 看不到就放掉，再打開時從存檔接著 / Hidden, it lets go of the data; shown again, it goes on from the saved file.
        usage->hide();
        QCOMPARE(list->topLevelItemCount(), 0);
        QVERIFY(QFile::remove(log));
        usage->show();
        QTRY_COMPARE_WITH_TIMEOUT(total->text(), QString("500 tokens, price unavailable"), kTimeoutMs);
    }

    void refreshAgentUsageAndLimits() {
        const QString log = qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/projects/p/s1.jsonl";
        const QString limits = QDir(je::configDirectory()).filePath(je::kClaudeLimitsFile);
        const auto record = [&](const QString& id, int tokens, int used) {
            write(log, read(log) + claudeReply(id, "C:/x", "claude-next", tokens));
            const QByteArray status = QStringLiteral(R"({"rate_limits":{"five_hour":{"used_percentage":%1,"resets_at":%2}}})")
                                          .arg(used).arg(QDateTime::currentSecsSinceEpoch() + 3600).toUtf8();
            QVERIFY(je::recordClaudeLimits(limits, status));
        };
        record("a", 5, 1);
        QWidget window;
        QFileSystemWatcher files;
        je::AgentMonitor monitor(QDir(je::configDirectory()).filePath("agents"), &files);
        je::AgentWatch watch(&monitor, [] { return QHash<qint64, QString>{}; }, &window);
        je::AgentLimitWatch quotas(je::configDirectory());
        je::AgentLimitStrip strip(&quotas, &window);
        je::AgentPanel panel(&monitor, &watch, &quotas, je::configDirectory(), &window);
        window.show();
        auto* total = panel.findChild<QLabel*>("usageTotal");
        auto* group = panel.findChild<QComboBox*>("usageGroup");
        group->setCurrentText("By agent");
        QTRY_VERIFY_WITH_TIMEOUT(total->text().startsWith("5 tokens"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(strip.toolTip().contains("99% left"), kTimeoutMs);

        panel.findChild<QTabWidget*>("agentPages")->setCurrentIndex(1);
        auto* refresh = panel.findChild<QToolButton*>("agentUsageRefresh");
        QVERIFY(refresh && refresh->isVisible());
        record("b", 45, 25);
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(total->text().startsWith("50 tokens"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(strip.toolTip().contains("75% left"), kTimeoutMs);
        QCOMPARE(panel.findChild<QLabel*>("limitPercent")->text(), QString("75%"));
        QCOMPARE(group->currentText(), QString("By agent"));

        record("c", 450, 90);
        panel.findChild<QToolButton*>("usageRefresh")->click();
        QTRY_VERIFY_WITH_TIMEOUT(total->text().startsWith("500 tokens"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(strip.toolTip().contains("10% left"), kTimeoutMs);

        const QFileInfo original(log);
        const QDateTime modified = original.lastModified();
        QByteArray corrected = read(log);
        corrected.replace("\"output_tokens\":450", "\"output_tokens\":650");
        QCOMPARE(corrected.size(), original.size());
        write(log, corrected);
        QFile file(log);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(modified, QFileDevice::FileModificationTime));
        file.close();
        QCOMPARE(QFileInfo(log).lastModified(), modified);
        panel.findChild<je::AgentUsageView*>()->refresh();
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(total->text().startsWith("700 tokens"), kTimeoutMs);
    }

    void manualRefreshRechecksClaudeLimitsWithMatchingFileMetadata() {
        const QString path = QDir(je::configDirectory()).filePath(je::kClaudeLimitsFile);
        const auto now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const auto report = [&](int used) {
            QVERIFY(je::saveLimits(path, {{je::kClaudeCode, {}, 300, double(used), now.addSecs(3600), now}}));
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(now, QFileDevice::FileModificationTime));
        };
        report(25);
        Window w;
        auto* strip = w.window.findChild<je::AgentLimitStrip*>();
        QTRY_VERIFY_WITH_TIMEOUT(strip->toolTip().contains("75% left"), kTimeoutMs);
        const QFileInfo before(path);
        const auto size = before.size();
        const auto modified = before.lastModified();
        for (const char* button : {"agentUsageRefresh", "usageRefresh"}) {
            report(90);
            QCOMPARE(QFileInfo(path).size(), size);
            QCOMPARE(QFileInfo(path).lastModified(), modified);
            w.find<QToolButton>(button)->click();
            QTRY_VERIFY_WITH_TIMEOUT(strip->toolTip().contains("10% left"), 3000);
            report(25);
            w.find<QToolButton>(button)->click();
            QTRY_VERIFY_WITH_TIMEOUT(strip->toolTip().contains("75% left"), 3000);
        }
    }

    void weeklyClaudeSnapshotStillOffersStatusLineSetup() {
        const auto now = QDateTime::currentDateTimeUtc();
        const QString path = QDir(je::configDirectory()).filePath(je::kClaudeLimitsFile);
        QVERIFY(QDir().mkpath(qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/projects"));
        QVERIFY(je::saveLimits(path, {{je::kClaudeCode, {}, 10080, 25, now.addDays(2), now.addDays(-1)}}));
        Window w;
        auto* strip = w.window.findChild<je::AgentLimitStrip*>();
        QTRY_VERIFY_WITH_TIMEOUT(strip->toolTip().contains("as of"), kTimeoutMs);
        QVERIFY(w.find<QToolButton>("claudeLimits")->isVisible());
    }

    void theStatusLineIsConnectedOnRequest() {
        const QString settings = qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/settings.json";
        const QByteArray own = R"({"model": "opus", "statusLine": {"type": "command", "command": "my-line"}})";
        write(settings, own);
        QVERIFY(QDir().mkpath(qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/projects"));
        Window w;
        auto* offer = w.find<QToolButton>("claudeLimits");
        QTRY_VERIFY_WITH_TIMEOUT(offer->isVisible(), kTimeoutMs);
        const auto answer = [&w](const QString& choice) {
            QTimer::singleShot(0, &w.window, [choice] {
                auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(box != nullptr);
                for (QAbstractButton* button : box->buttons()) {
                    if (button->text().remove(u'&') == choice) {
                        button->click();
                        return;
                    }
                }
                box->reject();
                QFAIL("no such button");
            });
        };
        answer("Cancel");
        offer->click();
        QCOMPARE(read(settings), own);
        answer("Connect");
        offer->click();
        const QByteArray now = read(settings);
        QVERIFY2(je::passesClaudeLimits(now), now.constData());
        QVERIFY(now.startsWith("{\"model\": \"opus\", \"statusLine\": {\"type\": \"command\", \"command\": \""));
        QVERIFY(now.contains("--claude-limits --pass-on | my-line"));
        QTRY_VERIFY_WITH_TIMEOUT(!offer->isVisible(), kTimeoutMs);

        // 接上的那一份被刪掉後，按鈕會回來，再按一次就換成這一份
        // Once the copy it was connected to is deleted, the button returns and connects this copy in its place.
        const QString helper = je::claudeLimitsHelper(now);
        QByteArray gone = now;
        gone.replace(helper.toUtf8(), (qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/gone/JEditorMcp.exe").toUtf8());
        QVERIFY(!helper.isEmpty() && gone != now);
        write(settings, gone);
        w.window.findChild<je::AgentLimitWatch*>()->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(offer->isVisible(), kTimeoutMs);
        answer("Connect");
        offer->click();
        QCOMPARE(read(settings), now);
        QTRY_VERIFY_WITH_TIMEOUT(!offer->isVisible(), kTimeoutMs);
    }

    void limitsAreShownUntilTheyReset() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QByteArray status = QStringLiteral(R"({"rate_limits":{"five_hour":{"used_percentage":91.2,"resets_at":%1},"seven_day":{"used_percentage":40,"resets_at":%2}}})")
                                      .arg(now.addSecs(3600).toSecsSinceEpoch()).arg(now.addSecs(-60).toSecsSinceEpoch()).toUtf8();
        write(qEnvironmentVariable("CLAUDE_CONFIG_DIR") + "/projects/p/s1.jsonl", claudeReply("a", "C:/x", "claude-opus-5-6", 5));
        Window w;
        auto* strip = w.window.findChild<je::AgentLimitStrip*>();
        auto* ask = w.find<QToolButton>("claudeLimits");
        QTRY_VERIFY_WITH_TIMEOUT(ask->isVisible(), kTimeoutMs);
        QVERIFY(strip->isHidden());
        QVERIFY(je::recordClaudeLimits(QDir(je::configDirectory()).filePath(je::kClaudeLimitsFile), status));
        // Codex 同時也有，兩個一起顯示 / Codex has some as well, and both are shown at once.
        write(qEnvironmentVariable("CODEX_HOME") + "/sessions/2026/12/25/rollout-1.jsonl",
              QStringLiteral(R"j({"timestamp":"%1","type":"event_msg","payload":{"type":"token_count","rate_limits":{"limit_name":null,"primary":{"used_percent":25,"window_minutes":10080,"resets_at":%2}}}})j")
                      .arg(now.toString(Qt::ISODateWithMs)).arg(now.addDays(2).toSecsSinceEpoch()).toUtf8() + '\n');
        auto* watch = w.window.findChild<je::AgentLimitWatch*>();
        watch->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(watch->quotas().size(), 2, kTimeoutMs);
        QVERIFY(!ask->isVisible());
        QList<double> left;
        for (const je::AgentLimitBar* bar : w.panel->findChildren<je::AgentLimitBar*>()) {
            left.append(qRound(bar->left() * 10) / 10.0);
        }
        QCOMPARE(left, (QList<double>{8.8, 75}));
        QStringList texts;
        for (const QLabel* label : w.panel->findChildren<QLabel*>("limitPercent")) {
            texts.append(label->text());
        }
        QCOMPARE(texts, (QStringList{"8%", "75%"}));
        // 狀態列放得下時兩個都在，擠的時候留剩最少的 / The status bar has both where there is room, and keeps the one with the least left where there is not.
        QVERIFY(strip->isVisible() && strip->toolTip().contains("8% left") && strip->toolTip().contains("75% left"));
        QCOMPARE(strip->sizeHint().width(), 2 * strip->minimumSizeHint().width());
        QCOMPARE(strip->focusPolicy(), Qt::TabFocus);
        w.panel->parentWidget()->setFocus();
        strip->click();
        QTRY_VERIFY(w.panel->isVisible());
    }
};

QTEST_MAIN(TestAgentPanel)
#include "test_agent_panel.moc"
