#include "core/WorkflowSession.h"

#include <QtTest>

using namespace je;

class TestWorkflowSession : public QObject {
    Q_OBJECT

    const WorkflowDefinition plan_{.id = "example", .name = "Review",
                                   .steps = {{.id = "check", .goal = "Check", .task = WorkflowCheck{.slot = "local"}}}};
    const WorkflowSample sample_{.tree = QString(40, u'1')};
    const QByteArray digest_ = QByteArray(32, 'x');

private slots:
    void savesBeforeActionAndOnlyOnce() {
        QTemporaryDir config;
        const auto project = config.filePath("project");
        WorkflowSession writer(config.path(), project);
        bool created = false;
        writer.create(plan_, digest_, sample_.tree, [&](bool ok) { created = ok; });
        QVERIFY(writer.busy());
        QTRY_VERIFY(created);
        QVERIFY(writer.active());
        QCOMPARE(writer.run().initialTree, sample_.tree);
        auto invalid = writer.run();
        invalid.initialTree = "not-a-tree";
        QVERIFY(!decodeWorkflowRun(encodeWorkflowRun(invalid)));
        int count = 0;
        QString key;
        const auto id = writer.run().id;
        const auto deliver = [&](const QString& permit) {
            if (permit.isEmpty()) return;
            ++count;
            key = permit;
            QVERIFY(writer.authorized(id, key));
            WorkflowRunFile copy(config.path(), project, id);
            WorkflowRun stored;
            QVERIFY(copy.open(stored).isEmpty());
            QVERIFY(!copy.writable());
            QCOMPARE(stored.initialTree, sample_.tree);
            QCOMPARE(stored.attempts.last().id, key);
            QVERIFY(stored.pending());
        };
        writer.prepare(plan_, "check", WorkflowAction::Check, sample_, deliver);
        writer.prepare(plan_, "check", WorkflowAction::Check, sample_, deliver);
        QTRY_COMPARE(count, 1);
        writer.settle("earlier", key, {WorkflowOutcome::Passed});
        QVERIFY(writer.run().pending());
        bool paused = false;
        writer.setStatus(WorkflowStatus::Paused, [&](bool ok) { paused = ok; });
        writer.settle(id, key, {WorkflowOutcome::Passed});
        QTRY_VERIFY(paused && !writer.busy() && !writer.run().pending());
        QCOMPARE(writer.run().attempts.last().result.outcome, WorkflowOutcome::Passed);
        QVERIFY(!writer.authorized(id, key));
        const auto before = encodeWorkflowRun(writer.run());
        writer.settle(id, key, {WorkflowOutcome::Passed});
        QVERIFY(!writer.busy());
        QCOMPARE(encodeWorkflowRun(writer.run()), before);
        WorkflowSession viewer(config.path(), project);
        bool opened = false;
        viewer.open(id, [&](bool ok) { opened = ok; });
        QTRY_VERIFY(opened);
        QVERIFY(!viewer.writable());
        QCOMPARE(encodeWorkflowRun(viewer.run()), before);
        QVERIFY(viewer.release());
        QVERIFY(writer.release());
        opened = false;
        viewer.open(id, [&](bool ok) { opened = ok; });
        QTRY_VERIFY(opened);
        QVERIFY(viewer.writable());
        bool removed = false;
        viewer.remove([&](bool ok) { removed = ok; });
        QTRY_VERIFY(removed);
        QVERIFY(WorkflowRunFile::list(config.path(), project).isEmpty());
    }

    void inconsistentLiveOutcomesCannotPass() {
        QTemporaryDir config;
        const auto project = config.filePath("project");
        WorkflowSession writer(config.path(), project);
        writer.create(plan_, digest_, sample_.tree, [](bool ok) { QVERIFY(ok); });
        QTRY_VERIFY(writer.active());
        const auto run = writer.run().id;
        QString first;
        writer.prepare(plan_, "check", WorkflowAction::Check, sample_, [&](auto attempt) { first = attempt; });
        QTRY_VERIFY(!first.isEmpty());
        writer.settle(run, first, {WorkflowOutcome::Passed});
        writer.settle(run, first, {WorkflowOutcome::Failed});
        QTRY_VERIFY(!writer.busy());
        QCOMPARE(writer.run().attempts.first().result.outcome, WorkflowOutcome::Unverified);
        auto sample = sample_;
        sample.verified.insert(first);
        QVERIFY(!writer.run().inspect(plan_, sample).canAccept);
        QString second;
        writer.prepare(plan_, "check", WorkflowAction::Check, sample_, [&](auto attempt) { second = attempt; });
        QTRY_VERIFY(!second.isEmpty());
        writer.settle(run, second, {WorkflowOutcome::Passed});
        QTRY_VERIFY(!writer.busy());
        sample.verified.insert(second);
        QVERIFY(writer.run().inspect(plan_, sample).canAccept);
        writer.settle(run, first, {WorkflowOutcome::Failed});
        QVERIFY(!writer.busy());
        writer.settle(run, second, {WorkflowOutcome::Failed});
        QTRY_VERIFY(!writer.busy());
        QVERIFY(!writer.run().inspect(plan_, sample).canAccept);
        QVERIFY(writer.release());
        writer.open(run, [](bool ok) { QVERIFY(ok); });
        QTRY_VERIFY(writer.active());
        QCOMPARE(writer.run().attempts.last().result.outcome, WorkflowOutcome::Unverified);
        writer.settle(run, second, {WorkflowOutcome::Passed});
        QVERIFY(!writer.busy());
        QVERIFY(writer.release());
        QTRY_VERIFY(!QFileInfo::exists(WorkflowRunFile(config.path(), project, run).path() + ".lock"));
    }

    void saveFailureNeverAuthorizesOrReplays() {
        QTemporaryDir config;
        const auto project = config.filePath("project");
        WorkflowSession writer(config.path(), project);
        QSignalSpy problems(&writer, &WorkflowSession::problem);
        writer.create(plan_, digest_, sample_.tree, [](bool ok) { QVERIFY(ok); });
        QTRY_VERIFY(writer.active());
        const auto id = writer.run().id;
        WorkflowRunFile file(config.path(), project, id);
        auto replace = [&](const QByteArray& bytes) {
            QSaveFile output(file.path());
            QVERIFY(output.open(QIODevice::WriteOnly));
            QCOMPARE(output.write(bytes), bytes.size());
            QVERIFY(output.commit());
        };
        replace("changed");
        bool refused = false;
        writer.prepare(plan_, "check", WorkflowAction::Check, sample_, [&](auto key) { refused = key.isEmpty(); });
        QTRY_VERIFY(refused);
        QCOMPARE(problems.size(), 1);
        QVERIFY(writer.run().attempts.isEmpty());
        replace(encodeWorkflowRun(writer.run()));
        QString key;
        writer.prepare(plan_, "check", WorkflowAction::Check, sample_, [&](auto attempt) { key = attempt; });
        QTRY_VERIFY(!key.isEmpty());
        const auto saved = encodeWorkflowRun(writer.run());
        replace("changed again");
        writer.settle(id, key, {WorkflowOutcome::Passed});
        QTRY_VERIFY(writer.needsSave());
        QVERIFY(!writer.release());
        QVERIFY(!writer.authorized(id, key));
        QVERIFY(!writer.active());
        replace(saved);
        writer.retry();
        QTRY_VERIFY(!writer.busy() && !writer.needsSave());
        QCOMPARE(writer.run().attempts.size(), 1);
        QVERIFY(!writer.run().pending());
        QVERIFY(!writer.run().inspect(plan_, sample_).canAccept);
        auto live = sample_;
        live.verified.insert(key);
        writer.accept(plan_, live, [](bool ok) { QVERIFY(ok); });
        QTRY_COMPARE(writer.run().status, WorkflowStatus::Accepted);
        QVERIFY(writer.release());
        QTRY_VERIFY(!QFileInfo::exists(file.path() + ".lock"));
    }

    void closingDuringReservationDropsCallback() {
        QTemporaryDir config;
        const auto project = config.filePath("project");
        QString id;
        bool invoked = false;
        {
            WorkflowSession writer(config.path(), project);
            writer.create(plan_, digest_, sample_.tree, [](bool ok) { QVERIFY(ok); });
            QTRY_VERIFY(writer.active());
            id = writer.run().id;
            writer.prepare(plan_, "check", WorkflowAction::Check, sample_, [&](auto) { invoked = true; });
        }
        // 讓重開排在先前的寫入與釋放之後。Windows 寫入期間從別處開檔會妨礙原子取代。
        // Queue the reopen behind the pending write and release. An overlapping reader can block replacement on Windows.
        WorkflowSession reopened(config.path(), project);
        reopened.open(id, [](bool ok) { QVERIFY(ok); });
        QTRY_VERIFY(!reopened.busy());
        QVERIFY(reopened.run().pending());
        QCOMPARE(WorkflowRunFile::list(config.path(), project).first().unresolved, 1);
        QVERIFY(!invoked);
        const auto prior = reopened.run().last("check")->id;
        QVERIFY(!reopened.authorized(id, prior));
        reopened.settle(id, prior, {WorkflowOutcome::Unverified});
        QTRY_VERIFY(!reopened.run().pending());
        QVERIFY(!reopened.run().inspect(plan_, sample_).canAccept);
        QVERIFY(reopened.release());
        QTRY_VERIFY(!QFileInfo::exists(WorkflowRunFile(config.path(), project, id).path() + ".lock"));
    }
};

QTEST_GUILESS_MAIN(TestWorkflowSession)
#include "test_workflow_session.moc"
