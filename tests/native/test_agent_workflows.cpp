#include "core/JsonTranslator.h"
#include "core/ReviewComments.h"
#include "core/WorkflowLibrary.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentWorkflows.h"
#include "ui/TerminalPanel.h"
#include "ui/TestsPanel.h"
#include "ui/WorkflowShareDialog.h"
#include "ui/WorkflowShelf.h"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QTabWidget>
#include <QTreeWidget>
#include <QtTest>

using namespace je;

namespace {

constexpr int kWait = 30000;

void write(const QString& path, const QByteArray& bytes) {
    QSaveFile output(path);
    QVERIFY(output.open(QIODevice::WriteOnly));
    QCOMPARE(output.write(bytes), bytes.size());
    QVERIFY(output.commit());
}

void whenModal(QObject* owner, const QString& name, std::function<void(QDialog*)> action) {
    auto* poll = new QTimer(owner);
    auto remaining = std::make_shared<QDeadlineTimer>(kWait);
    QObject::connect(poll, &QTimer::timeout, owner, [poll, name, action, remaining] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog && (name.isEmpty() ? qobject_cast<QMessageBox*>(dialog) != nullptr : dialog->objectName() == name)) {
            poll->stop();
            poll->deleteLater();
            const auto cleanup = qScopeGuard([guard = QPointer(dialog)] {
                if (guard && guard->isVisible()) guard->reject();
            });
            action(dialog);
        } else if (remaining->hasExpired()) {
            poll->stop();
            if (dialog) dialog->reject();
            QFAIL("Workflow confirmation did not appear");
        }
    });
    poll->start(10);
}

void approve(QObject* owner, std::function<void()> before = {}) {
    whenModal(owner, {}, [before](QDialog* dialog) {
        if (before) before();
        auto* box = qobject_cast<QMessageBox*>(dialog);
        box->button(QMessageBox::Ok)->click();
    });
}

void confirmStep(QObject* owner) {
    whenModal(owner, "workflowConfirmation", [](QDialog* dialog) {
        auto* list = dialog->findChild<QListWidget*>("workflowCriteria");
        auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(!ok->isEnabled());
        for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(Qt::Checked);
        QVERIFY(ok->isEnabled());
        ok->click();
    });
}

struct Window {
    QTemporaryDir root;
    QTemporaryDir config;
    QFileSystemWatcher watcher;
    AgentMonitor monitor{config.filePath("agents"), &watcher};
    TerminalPanel terminals;
    CheckpointQueue queue{config.path()};
    ReviewCommentStore comments{&queue};
    TestsPanel tests;
    WorkflowCheckContext context{ProjectLayout(root.path()), {}, qEnvironmentVariable("JEDITOR_TEST_PYTHON")};
    std::unique_ptr<AgentHandoffDialog> handoff;
    std::unique_ptr<AgentWorkflows> board;
    WorkflowLibrary library{config.path()};
    WorkflowSession* session = nullptr;
    WorkflowShelf* shelf = nullptr;
    QTreeWidget* steps = nullptr;
    QPushButton* primary = nullptr;
    QPushButton* accept = nullptr;

    Window() {
        queue.setProject(root.path());
        monitor.setProject(root.path());
        tests.setHandoffChecks(&queue, [this] { return context.unsaved; });
        tests.setIntegrationContext([this] { return root.path(); }, [] { return QString(); }, [] { return QString(); });
        handoff = std::make_unique<AgentHandoffDialog>(&monitor, &terminals, &queue, &comments, &tests, nullptr);
        handoff->setUnsavedCheck([this] { return context.unsaved; });
        board = std::make_unique<AgentWorkflows>(root.path(), config.path(), handoff.get(), &tests, [this] { return context; }, nullptr);
        session = board->findChild<WorkflowSession*>();
        shelf = board->findChild<WorkflowShelf*>();
        steps = board->findChild<QTreeWidget*>("workflowSteps");
        primary = button("workflowPrimary");
        accept = button("workflowAccept");
    }

    QPushButton* button(const char* name) const { return board->findChild<QPushButton*>(QLatin1StringView(name)); }
    QAction* action(const char* name) const { return board->findChild<QAction*>(QLatin1StringView(name)); }
    QString status() const { return board->findChild<QLabel*>("workflowStatus")->text(); }
    const WorkflowRun& run() const { return session->run(); }

    void preview(const WorkflowDefinition& plan) {
        const auto error = library.save(plan, {});
        QVERIFY2(error.isEmpty(), qPrintable(error));
        board->display();
        QTRY_VERIFY_WITH_TIMEOUT(button("workflowUse")->isEnabled(), kWait);
        button("workflowUse")->click();
        QCOMPARE(steps->topLevelItemCount(), plan.steps.size());
        QVERIFY(WorkflowRunFile::list(config.path(), root.path()).isEmpty());
    }

    void start() {
        approve(board.get());
        primary->click();
        QTRY_VERIFY_WITH_TIMEOUT(session->active(), kWait);
        QTRY_VERIFY_WITH_TIMEOUT(button("workflowResample")->isEnabled(), kWait);
    }
};

WorkflowDefinition manual() {
    return {.id = "manual", .name = "Cart", .steps = {{"one", "Check cart"}, {"two", "Audit", {"one"}}}};
}

}  // namespace

class TestAgentWorkflows : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(i18n);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#ifdef Q_OS_WIN
        const QDir fonts(QDir(qEnvironmentVariable("WINDIR")).filePath("Fonts"));
        for (const auto* name : {"msyh.ttc", "msgothic.ttc"}) QFontDatabase::addApplicationFont(fonts.filePath(name));
        const int font = QFontDatabase::addApplicationFont(fonts.filePath("msjh.ttc"));
        const auto families = QFontDatabase::applicationFontFamilies(font);
        if (!families.isEmpty()) qApp->setFont(QFont(families.first(), 10));
#endif
    }

    void humanAcceptanceChecksTheActualVersion() {
        Window w;
        write(w.root.filePath("a.py"), "x=1\n");
        w.preview(manual());
        w.start();
        const auto start = w.run().initialTree;
        QVERIFY(!start.isEmpty());
        QVERIFY(!w.accept->isEnabled());
        w.steps->setCurrentItem(w.steps->topLevelItem(1));
        QVERIFY(!w.primary->isEnabled());
        w.steps->setCurrentItem(w.steps->topLevelItem(0));
        confirmStep(w.board.get());
        w.primary->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.run().attempts.size(), 1, kWait);
        w.steps->setCurrentItem(w.steps->topLevelItem(1));
        confirmStep(w.board.get());
        w.primary->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.accept->isEnabled(), kWait);
        approve(w.board.get(), [&] { write(w.root.filePath("a.py"), "x=2\n"); });
        w.accept->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.status().contains("changed"), kWait);
        QCOMPARE(w.run().status, WorkflowStatus::Active);
        QVERIFY(!w.accept->isEnabled());
        for (int i = 0; i < 2; ++i) {
            w.steps->setCurrentItem(w.steps->topLevelItem(i));
            confirmStep(w.board.get());
            w.primary->click();
            QTRY_COMPARE_WITH_TIMEOUT(w.run().attempts.size(), i + 3, kWait);
        }
        approve(w.board.get());
        w.accept->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.run().status, WorkflowStatus::Accepted, kWait);
        QCOMPARE(w.run().acceptedTree, w.run().attempts.last().tree);
        QVERIFY(w.run().acceptedTree != start);
        QVERIFY(!w.primary->isEnabled());
        const auto id = w.run().id;
        approve(w.board.get());
        w.action("workflowRelease")->trigger();
        QTRY_VERIFY(w.run().id.isEmpty());
        emit w.shelf->openRequested(id);
        QTRY_COMPARE_WITH_TIMEOUT(w.run().status, WorkflowStatus::Accepted, kWait);
        QTRY_VERIFY(w.board->findChild<QPlainTextEdit*>("workflowAttempts")->toPlainText().contains(w.run().acceptedTree));
        QCOMPARE(w.run().initialTree, start);
        QVERIFY(w.board->findChild<QPlainTextEdit*>("workflowAttempts")->toPlainText().contains(start));
        approve(w.board.get());
        w.action("workflowRemove")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.run().id.isEmpty(), kWait);
        QVERIFY(w.library.load("manual", workflowDigest(manual())).plan);
    }

    void inputsStayLocalAndSharingTracksSelection() {
        Window w;
        auto plan = manual();
        plan.inputs.append(WorkflowInput{"focus", "Current focus"});
        plan.steps.first().goal = "Check {{input.focus}}";
        whenModal(w.board.get(), "workflowInputs", [](QDialog* dialog) {
            dialog->findChild<QLineEdit*>("workflowInput_focus")->setText("private run value");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        w.preview(plan);
        QVERIFY(w.board->findChild<QPlainTextEdit*>("workflowStepDetails")->toPlainText().contains("private run value"));
        w.start();
        QVERIFY(!encodeWorkflowRun(w.run()).contains("private run value"));
        w.action("workflowShare")->trigger();
        QPointer dialog = w.board->findChild<WorkflowShareDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        for (const auto* list : dialog->findChildren<QListWidget*>()) {
            for (int i = 0; i < list->count(); ++i) QVERIFY(!list->item(i)->text().contains("private run value"));
        }
        w.steps->setCurrentItem(w.steps->topLevelItem(1));
        QTRY_VERIFY(!dialog);
        w.action("workflowShare")->trigger();
        dialog = w.board->findChild<WorkflowShareDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        w.action("workflowAgents")->trigger();
        QTRY_VERIFY(!dialog);
        w.board->display();
        QTRY_VERIFY(w.action("workflowPause")->isEnabled());
        w.action("workflowPause")->trigger();
        QTRY_COMPARE(w.run().status, WorkflowStatus::Paused);
        QVERIFY(!w.action("workflowShare")->isEnabled());
        w.primary->click();
        QTRY_COMPARE(w.run().status, WorkflowStatus::Active);
        QTRY_VERIFY(w.action("workflowCancel")->isEnabled());
        approve(w.board.get());
        w.action("workflowCancel")->trigger();
        QTRY_COMPARE(w.run().status, WorkflowStatus::Cancelled);
        QVERIFY(!w.action("workflowTake")->isEnabled());
    }

    void reopenedAttemptNeverLaunches() {
        Window w;
        const WorkflowDefinition plan{.id = "tests", .name = "Checks",
                                      .steps = {{"check", "Check", {}, WorkflowCheck{"tests"}}}};
        const auto version = workflowDigest(plan);
        auto stored = WorkflowRun::start(w.root.path(), plan, version);
        const auto attempt = stored.prepare(plan, "check", WorkflowAction::Check, {QString(40, u'a'), {}});
        QVERIFY(!attempt.isEmpty());
        {
            WorkflowRunFile writer(w.config.path(), w.root.path(), stored.id);
            QVERIFY(writer.create(stored).isEmpty());
        }
        w.board->display();
        emit w.shelf->openRequested(stored.id);
        QTRY_VERIFY_WITH_TIMEOUT(w.action("workflowLocate")->isEnabled() && w.status().contains("missing"), kWait);
        QVERIFY(!w.accept->isEnabled());
        QVERIFY(w.library.repair(plan, version).isEmpty());
        emit w.shelf->restored();
        QTRY_VERIFY_WITH_TIMEOUT(w.steps->topLevelItemCount() == 1 && w.action("workflowRecover")->isEnabled(), kWait);
        QSignalSpy started(w.board->findChild<WorkflowChecks*>(), &WorkflowChecks::launchRequested);
        approve(w.board.get());
        w.action("workflowRecover")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.run().pending(), kWait);
        QCOMPARE(w.run().attempts.last().result.outcome, WorkflowOutcome::Unverified);
        QCOMPARE(w.run().attempts.size(), 1);
        QCOMPARE(started.size(), 0);
        QVERIFY(!w.accept->isEnabled());
    }

    void twoChecksRunOnlyWithDurableAuthority() {
        Window w;
        QVERIFY(QFileInfo::exists(w.context.interpreter));
        const auto trace = w.config.filePath("runs.txt");
        write(w.root.filePath("check.py"), "open(r'" + trace.toUtf8() + "', 'a').write('ok')\n");
        RunConfig config;
        config.name = "local environment";
        config.target = "check.py";
        w.context.configs = {config};
        const WorkflowDefinition plan{.id = "tests", .name = "Checks",
                     .steps = {{"first", "One", {}, WorkflowCheck{"slot"}}, {"second", "Two", {"first"}, WorkflowCheck{"slot"}}}};
        w.preview(plan);
        w.primary->click();
        QVERIFY(w.run().id.isEmpty());
        auto* configs = w.board->findChild<QComboBox*>("workflowConfig");
        const auto configIndex = configs->findData(config.name);
        QVERIFY(configIndex > 0);
        configs->setCurrentIndex(configIndex);
        auto* run = w.button("workflowConfirmCheck");
        auto* preview = w.button("workflowPreviewCheck");
        QVERIFY(!QFileInfo::exists(trace));
        w.start();
        QVERIFY(!QFileInfo::exists(trace));
        for (int i = 0; i < 2; ++i) {
            w.steps->setCurrentItem(w.steps->topLevelItem(i));
            QTRY_VERIFY_WITH_TIMEOUT(preview->isEnabled(), kWait);
            preview->click();
            QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), kWait);
            QCOMPARE(w.run().attempts.size(), i);
            run->click();
            run->click();
            QTRY_COMPARE_WITH_TIMEOUT(w.run().attempts.size(), i + 1, kWait);
            QTRY_VERIFY_WITH_TIMEOUT(!w.run().pending() && w.button("workflowResample")->isEnabled(), kWait);
            QCOMPARE(w.run().attempts.at(i).result.outcome, WorkflowOutcome::Passed);
            QFile seen(trace);
            QVERIFY(seen.open(QIODevice::ReadOnly));
            QCOMPARE(seen.readAll(), QByteArray("ok").repeated(i + 1));
            QCOMPARE(w.accept->isEnabled(), i == 1);
        }
        w.context.configs[0].parameters = "changed";
        w.button("workflowResample")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.accept->isEnabled() && w.button("workflowResample")->isEnabled(), kWait);
        QVERIFY(w.run().status == WorkflowStatus::Active);
    }

    void handoffTakeoverAndIndependentWork() {
        Window w;
        WorkflowDefinition plan{.id = "team", .name = "Team"};
        for (int i = 0; i < 6; ++i) {
            const auto id = QStringLiteral("part-%1").arg(i);
            plan.steps.append({id, "Handle " + id, {}, WorkflowHandoff{.scope = {id + ".py"}, .criteria = {{"check", "Verify"}}}});
        }
        w.preview(plan);
        w.start();
        whenModal(w.board.get(), "workflowChooseStage", [](QDialog* dialog) {
            auto* list = dialog->findChild<QListWidget*>("workflowStageSteps");
            QCOMPARE(list->count(), 6);
            for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(Qt::Checked);
            auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            QVERIFY(!ok->isEnabled());
            list->item(5)->setCheckState(Qt::Unchecked);
            QVERIFY(ok->isEnabled());
            dialog->reject();
        });
        w.action("workflowStage")->trigger();
        QVERIFY(w.handoff->teamSummary().isEmpty());
        QVERIFY(w.run().attempts.isEmpty());
        approve(w.board.get());
        w.action("workflowTake")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(w.run().attempts.size(), 1, kWait);
        QCOMPARE(w.run().attempts.first().action, WorkflowAction::TakeOver);
        confirmStep(w.board.get());
        w.primary->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.run().attempts.size(), 2, kWait);
        QVERIFY(!w.accept->isEnabled());
        w.steps->setCurrentItem(w.steps->topLevelItem(5));
        QVERIFY(w.primary->isEnabled());
        QVERIFY(!w.run().last("part-5"));
    }

    void keyboardAndLanguages_data() {
        QTest::addColumn<QString>("locale");
        for (const auto& language : builtInLanguages()) QTest::newRow(qPrintable(language.locale)) << language.locale;
    }

    void keyboardAndLanguages() {
        QFETCH(QString, locale);
        JsonTranslator translator;
        if (locale != "en") {
            QVERIFY(translator.loadFile(":/i18n/" + locale + ".json"));
            QVERIFY(qApp->installTranslator(&translator));
        }
        const auto cleanup = qScopeGuard([&] { qApp->removeTranslator(&translator); });
        Window w;
        w.board->resize(510, 510);
        w.preview(manual());
        if (locale != "en") QVERIFY(w.board->windowTitle() != "Agent Workflows");
        const auto shots = qEnvironmentVariable("JEDITOR_WORKFLOW_SCREENSHOTS");
        if (!shots.isEmpty()) QVERIFY(w.board->grab().save(shots + "/workflow-list-" + locale + ".png"));
        QVERIFY2(w.board->width() <= 510, qPrintable(QString::number(w.board->width())));
        auto* detail = w.board->findChild<QTabWidget*>("workflowDetails");
        QVERIFY(!detail->isVisible());
        w.steps->setFocus();
        QTest::keyClick(w.steps, Qt::Key_Down);
        QCOMPARE(w.steps->currentItem()->text(0), QString("two"));
        QTest::keyClick(w.steps, Qt::Key_Return);
        QTRY_VERIFY(detail->isVisible());
        QVERIFY(!w.steps->isVisible());
        const auto dir = qEnvironmentVariable("JEDITOR_WORKFLOW_SCREENSHOTS");
        if (!dir.isEmpty()) QVERIFY(w.board->grab().save(dir + "/workflow-" + locale + ".png"));
        QTest::keyClick(w.board.get(), Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(w.steps->isVisible());
        QCOMPARE(w.steps->currentItem()->text(0), QString("two"));
        w.board->resize(960, 720);
        QTRY_VERIFY(w.steps->isVisible() && detail->isVisible());
        if (!dir.isEmpty()) QVERIFY(w.board->grab().save(dir + "/workflow-wide-" + locale + ".png"));
    }
};

QTEST_MAIN(TestAgentWorkflows)
#include "test_agent_workflows.moc"
