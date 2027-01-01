#include "WorkflowFixture.h"

using namespace je;
using namespace workflow_fixture;

namespace {

WorkflowDefinition manual() {
    return {.id = "manual", .name = "Cart", .steps = {{"one", "Check cart"}, {"two", "Audit", {"one"}}}};
}

WorkflowDefinition assignments(int count) {
    WorkflowDefinition plan{.id = "team", .name = "Team"};
    for (int i = 0; i < count; ++i) {
        const auto id = QStringLiteral("part-%1").arg(i);
        plan.steps.append({id, "Handle " + id, {}, WorkflowHandoff{.scope = {id + ".py"}, .criteria = {{"check", "Verify"}}}});
    }
    return plan;
}

void stage(Window& w, int first, int count, const QString& owner = {}) {
    chooseStep(w, first);
    auto* link = w.board->findChild<WorkflowLink*>();
    whenModal(w.board.get(), "workflowChooseStage", [=](QDialog* dialog) {
        auto* list = dialog->findChild<QListWidget*>("workflowStageSteps");
        for (int index = first; index < first + count; ++index) list->item(index)->setCheckState(Qt::Checked);
        if (!owner.isEmpty()) {
            auto* recipient = dialog->findChild<QComboBox*>("workflowDraftOwner");
            QVERIFY(recipient->findData(owner) > 0);
            recipient->setCurrentIndex(recipient->findData(owner));
        }
        auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(ok->isEnabled());
        ok->click();
    });
    bool saved = false;
    whenModal(w.board.get(), "teamName", [&saved](QDialog* plan) {
        plan->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        saved = true;
    });
    QSignalSpy changed(w.handoff.get(), &AgentHandoffDialog::receiptsChanged);
    w.action("workflowStage")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(saved && changed.size() >= 2 && link->canRetire(), kWait);
    QCOMPARE(link->steps().size(), count);
    w.handoff->reject();
    resample(w);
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
        w.preview(assignments(6));
        w.start();
        QCOMPARE(w.board->issues().size(), 6);
        emit w.handoff->receiptsChanged();
        const auto shared = w.board->issues();
        QCOMPARE(shared.size(), 1);
        QCOMPARE(shared.first().affected.size(), 6);
        QVERIFY(shared.first().targets.last().endsWith("/part-5"));
        w.button("workflowResample")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.action("workflowStage")->isEnabled(), kWait);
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

    void fromDraftSuggestsAnIndependentReviewWithoutSavingIt() {
        Window w;
        write(w.root.filePath("billing.py"), "price = 1\n");
        w.handoff->useWorkflow({}, "billing.py");
        w.board->display();
        auto* button = w.button("workflowFromDraft");
        QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), kWait);
        bool checked = false;
        whenModal(w.board.get(), "workflowEditor", [&](QDialog* dialog) {
            QCOMPARE(dialog->findChild<QPlainTextEdit*>("workflowScope")->toPlainText(), QString("billing.py"));
            QCOMPARE(dialog->findChild<QComboBox*>("workflowRole")->currentData().toInt(), int(PartRole::Review));
            QVERIFY(!dialog->findChild<QPlainTextEdit*>("workflowGoal")->toPlainText().isEmpty());
            checked = true;
            dialog->reject();
        });
        button->click();
        QVERIFY(checked);
        QVERIFY(!w.session->active());
        QVERIFY(w.library.current("new-workflow").digest.isEmpty());
        QVERIFY(!w.board->findChild<WorkflowLink*>()->context().empty());
    }

    void keepVerifiedWorkIntoTheNextStage() {
        Window w;
        w.preview(assignments(7));
        w.start();
        auto* link = w.board->findChild<WorkflowLink*>();
        stage(w, 0, 5);
        if (QTest::currentTestFailed()) return;
        QVERIFY(!link->linked("part-5"));
        for (int i = 0; i < 5; ++i) {
            chooseStep(w, i);
            confirmOwner(w, true);
            if (QTest::currentTestFailed()) return;
            confirm(w, i);
            if (QTest::currentTestFailed()) return;
        }
        QCOMPARE(w.run().attempts.size(), 10);
        auto* finish = w.action("workflowFinishStage");
        QVERIFY(finish->isEnabled());
        whenModal(w.board.get(), {}, [](QDialog* dialog) { dialog->reject(); });
        finish->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(finish->isEnabled(), kWait);
        QVERIFY(link->hasStage());
        approve(w.board.get());
        finish->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!link->hasStage() && w.action("workflowStage")->isEnabled(), kWait);
        QCOMPARE(w.board->issues().size(), 2);
        stage(w, 5, 2);
        if (QTest::currentTestFailed()) return;
        QVERIFY(link->linked("part-5"));
        for (int i = 0; i < 5; ++i) QCOMPARE(w.steps->topLevelItem(i)->text(1), QString("Verified"));
        for (int i : {5, 6}) {
            chooseStep(w, i);
            confirmOwner(w, true);
            if (QTest::currentTestFailed()) return;
            confirm(w, i);
            if (QTest::currentTestFailed()) return;
        }
        QVERIFY(w.accept->isEnabled());
        write(w.root.filePath("part-2.py"), "changed\n");
        resample(w);
        QVERIFY(!w.accept->isEnabled());
        QVERIFY(w.steps->topLevelItem(2)->text(1) != "Verified");
    }

    void reopeningACommentInvalidatesOnlyItsRetiredAssignment() {
        Window w;
        write(w.root.filePath("part-0.py"), "value = 1\n");
        w.preview(assignments(2));
        w.start();
        bool loaded = false;
        w.comments.whenLoaded(w.board.get(), [&] { loaded = true; });
        QTRY_VERIFY_WITH_TIMEOUT(loaded, kWait);
        ReviewComment note;
        note.path = "part-0.py";
        note.line = 1;
        note.text = "Keep this comment local";
        note.tree = w.run().initialTree;
        note.written = QDateTime::currentDateTimeUtc();
        const int id = w.comments.add(note);
        QVERIFY(id > 0);
        QTRY_VERIFY_WITH_TIMEOUT(!w.comments.busy(), kWait);
        w.handoff->useWorkflow({id}, "part-0.py");
        stage(w, 0, 2, "part-0");
        if (QTest::currentTestFailed()) return;
        w.comments.setHandled(id, true, "Reviewed");
        QTRY_VERIFY_WITH_TIMEOUT(!w.comments.busy(), kWait);
        resample(w);
        for (int i : {0, 1}) {
            chooseStep(w, i);
            confirmOwner(w, true);
            if (QTest::currentTestFailed()) return;
            confirm(w, i);
            if (QTest::currentTestFailed()) return;
        }
        QVERIFY(w.accept->isEnabled());
        approve(w.board.get());
        w.action("workflowFinishStage")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.action("workflowStage")->isEnabled(), kWait);
        QVERIFY(w.accept->isEnabled());
        w.comments.setHandled(id, false);
        QTRY_VERIFY_WITH_TIMEOUT(!w.comments.busy(), kWait);
        resample(w);
        QVERIFY(!w.accept->isEnabled());
        QCOMPARE(w.steps->topLevelItem(1)->text(1), QString("Verified"));
        QVERIFY(w.steps->topLevelItem(0)->text(1).contains("comment"));
        w.comments.setHandled(id, true, "Updated");
        QTRY_VERIFY_WITH_TIMEOUT(!w.comments.busy(), kWait);
        resample(w);
        QVERIFY(!w.accept->isEnabled());
        confirm(w, 0);
        QVERIFY(w.accept->isEnabled());
        w.comments.remove(id);
        QTRY_VERIFY_WITH_TIMEOUT(!w.comments.busy(), kWait);
        resample(w);
        QVERIFY(!w.accept->isEnabled());
    }

    void browseLargestPlanWithFiveActiveAssignments() {
        Window w;
        w.preview(assignments(64));
        w.start();
        stage(w, 0, 5);
        if (QTest::currentTestFailed()) return;
        auto* link = w.board->findChild<WorkflowLink*>();
        auto* search = w.board->findChild<QLineEdit*>("workflowSearch");
        auto* templates = w.board->findChild<QListWidget*>("workflowTemplates");
        const bool benchmark = qEnvironmentVariableIsSet("JEDITOR_WORKFLOW_BENCH");
        for (int i = 0; i < (benchmark ? 21 : 1); ++i) {
            QElapsedTimer timer;
            timer.start();
            w.steps->setCurrentItem(w.steps->topLevelItem(63 - i));
            const auto selectUs = timer.nsecsElapsed() / 1000;
            QCOMPARE(w.board->issues().size(), 64);
            timer.start();
            search->setText("absent");
            const auto filterUs = timer.nsecsElapsed() / 1000;
            QVERIFY(templates->item(0)->isHidden());
            search->clear();
            QVERIFY(!templates->item(0)->isHidden());
            qint64 cancelUs = -1;
            whenModal(w.board.get(), {}, [&](QDialog* dialog) {
                timer.start();
                dialog->reject();
                cancelUs = timer.nsecsElapsed() / 1000;
            });
            w.action("workflowFinishStage")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(cancelUs >= 0, kWait);
            QCOMPARE(link->steps().size(), 5);
            QVERIFY(w.run().attempts.isEmpty());
            if (benchmark) qInfo() << "WorkflowBoardUs" << selectUs << filterUs << cancelUs;
        }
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
        QTest::keyClick(w.steps, Qt::Key_Enter, Qt::KeypadModifier);
        QTRY_VERIFY(detail->isVisible());
        QVERIFY(!w.session->active());
        QTest::keyClick(w.board.get(), Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(w.steps->isVisible());
        w.board->resize(960, 720);
        QTRY_VERIFY(w.steps->isVisible() && detail->isVisible());
        if (!dir.isEmpty()) QVERIFY(w.board->grab().save(dir + "/workflow-wide-" + locale + ".png"));
    }
};

QTEST_MAIN(TestAgentWorkflows)
#include "test_agent_workflows.moc"
