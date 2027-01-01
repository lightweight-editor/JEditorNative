#include "core/WorkflowDefinition.h"
#include "ui/MainWindow.h"
#include "ui/WorkflowShareDialog.h"

#include "McpClient.h"
#include "McpWorkflowFixture.h"
#include "RestoreWorkingDirectory.h"

#include <QListWidget>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThreadPool>

using namespace mcp_fixture;

namespace {

const QString kVersion(64, 'c');

je::WorkflowStep templateStep() {
    je::WorkflowHandoff handoff;
    handoff.scope = QStringList{"private/file.py"};
    handoff.criteria = {{"case", "Check the second order"}, {"other", "A private condition"}, {"unsafe", "token=example"}};
    return {"review", "Compare {{input.focus}}", {"previous"}, handoff};
}

struct Consent {
    QListWidget* fields;
    QPushButton* share;
    QPushButton* revoke;
    QPushButton* refresh;
    QPlainTextEdit* preview;
    QPlainTextEdit* progress;

    explicit Consent(je::WorkflowShareDialog& dialog)
        : fields(dialog.findChild<QListWidget*>("workflowShareFields")), share(dialog.findChild<QPushButton*>("workflowShareStart")),
          revoke(dialog.findChild<QPushButton*>("workflowShareRevoke")), refresh(dialog.findChild<QPushButton*>("workflowShareRefresh")),
          preview(dialog.findChild<QPlainTextEdit*>("workflowSharePreview")), progress(dialog.findChild<QPlainTextEdit*>("workflowShareProgress")) {}

    bool complete() const { return fields && share && revoke && refresh && preview && progress; }
};

void verifySelection(const QJsonObject& shared, const QString& runId, const QString& attempt, const QString& root) {
    QCOMPARE(shared.value("step_id").toString(), QString("review"));
    QCOMPARE(shared.value("version").toString(), kVersion);
    QCOMPARE(shared.value("attempt_id").toString(), attempt);
    QCOMPARE(shared.value("items").toArray().size(), 1);
    const auto bytes = QJsonDocument(shared).toJson();
    for (const auto* hidden : {"private", "previous", "example", "Compare", "input", "scope", "receipt"}) QVERIFY(!bytes.contains(hidden));
    QVERIFY(!bytes.contains(runId.toUtf8()));
    QVERIFY(!bytes.contains(root.toUtf8()));
}

}  // namespace

class TestWorkflowShareDialog : public QObject {
    Q_OBJECT

private slots:
    void keyboardSelectionIsPrivateUntilShared() {
        QTemporaryDir dir;
        je::WorkflowShareDialog dialog(dir.path(), newId(), kVersion, newId(), templateStep());
        dialog.resize(440, 450);
        dialog.show();
        const Consent ui(dialog);
        QVERIFY(ui.complete());
        const auto* folder = dialog.findChild<QLineEdit*>();
        QVERIFY(folder && folder->isReadOnly());
        QCOMPARE(QDir::fromNativeSeparators(folder->text()), dir.path());
        QVERIFY(!ui.preview->toPlainText().contains(dir.path()));
        ui.fields->setCurrentRow(0);
        QTest::keyClick(ui.fields, Qt::Key_Space);
        QCOMPARE(ui.fields->item(0)->checkState(), Qt::Checked);
        QVERIFY(ui.preview->toPlainText().contains("Compare [input]"));
        QVERIFY(ui.share->isEnabled() && !ui.revoke->isEnabled());
        QTest::keyClick(ui.fields, Qt::Key_Escape);
        QVERIFY(!dialog.isVisible());
        Client client(dir.path(), {"--headless"});
        client.call("get_workflow_step");
        QVERIFY(client.failed);
    }

    void relayAndHeadlessSeeOnlyTheCheckedRows() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const auto root = dir.path();
        writeFile(dir.filePath("main.py"), "x = 1\n");
        je::MainWindow window;
        window.startWith(root);
        Client relay(root);
        Client headless(root, {"--headless"});
        const auto runId = newId();
        const auto attempt = newId();
        je::WorkflowShareDialog dialog(root, runId, kVersion, attempt, templateStep(), &window);
        dialog.show();
        const Consent ui(dialog);
        QVERIFY(ui.complete());
        QCOMPARE(ui.fields->count(), 4);
        QVERIFY(!ui.share->isEnabled());
        QVERIFY(!(ui.fields->item(3)->flags() & Qt::ItemIsEnabled));
        QVERIFY(!ui.fields->item(3)->text().contains("token=example"));
        ui.fields->item(1)->setCheckState(Qt::Checked);
        QVERIFY(ui.preview->toPlainText().contains("Check the second order"));
        QVERIFY(!ui.preview->toPlainText().contains("A private condition"));
        QVERIFY(ui.share->isEnabled());
        relay.call("get_workflow_step");
        QVERIFY(relay.failed);
        ui.share->click();
        QTRY_VERIFY(ui.refresh->isEnabled());
        const auto shared = workflowStep(relay);
        QVERIFY(!relay.failed);
        QCOMPARE(workflowStep(headless), shared);
        verifySelection(shared, runId, attempt, root);
        auto args = report(shared);
        args.insert("status", "ready_for_review");
        args.insert("note", "Checked <b>both</b>");
        const auto saved = relay.call("report_workflow_progress", args);
        QVERIFY(!relay.failed);
        QCOMPARE(headless.call("report_workflow_progress", args), saved);
        QVERIFY(!headless.failed);
        auto conflict = args;
        conflict.insert("note", "Different");
        relay.call("report_workflow_progress", conflict);
        QVERIFY(relay.failed);
        ui.refresh->click();
        QTRY_VERIFY(ui.progress->toPlainText().contains("Checked <b>both</b>"));
        QCOMPARE(ui.progress->toPlainText().count("Checked"), 1);
        QVERIFY(!ui.progress->toPlainText().contains("Different"));
        ui.revoke->click();
        denied(relay, args);
        denied(headless, args);
        QVERIFY(!ui.share->isEnabled());
    }

    void reGrantDoesNotReuseAnAttemptOrOldProgress() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(dir.path());
        Client first(dir.path());
        Client second(dir.path());
        QJsonObject stale;
        for (const auto& version : {kVersion, QString(64, 'd')}) {
            je::WorkflowShareDialog dialog(dir.path(), newId(), version, newId(), templateStep(), &window);
            dialog.show();
            const Consent ui(dialog);
            QVERIFY(ui.complete());
            ui.fields->item(0)->setCheckState(Qt::Checked);
            ui.share->click();
            QTRY_VERIFY(ui.refresh->isEnabled());
            const auto shared = workflowStep(first);
            QCOMPARE(shared["version"].toString(), version);
            QCOMPARE(workflowStep(second), shared);
            QCOMPARE(shared["items"].toArray().first().toObject()["text"].toString(), QString("Compare [input]"));
            if (!stale.isEmpty()) {
                first.call("report_workflow_progress", stale);
                QVERIFY(first.failed);
            }
            stale = report(shared);
            const auto receipt = first.call("report_workflow_progress", stale);
            QVERIFY(!first.failed);
            QCOMPARE(second.call("report_workflow_progress", stale), receipt);
            QVERIFY(!second.failed);
            auto invalid = stale;
            invalid.insert("accepted", true);
            const QJsonObject params{{"name", "report_workflow_progress"}, {"arguments", invalid}};
            QCOMPARE(first.ask("tools/call", params).value("error").toObject().value("code").toInt(), -32602);
            dialog.reject();
            denied(first, stale);
            denied(second, stale);
        }
    }

    void projectPermissionCanOnlyReduceAccess() {
        QTemporaryDir first;
        QTemporaryDir second;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(first.path());
        je::MainWindow other;
        other.startWith(second.path());
        Client relay(first.path());
        Client unrelated(second.path());
        je::WorkflowShareDialog dialog(first.path(), newId(), kVersion, newId(), templateStep(), &window);
        dialog.show();
        const Consent ui(dialog);
        QVERIFY(ui.complete());
        ui.fields->item(0)->setCheckState(Qt::Checked);
        ui.share->click();
        QTRY_VERIFY(ui.refresh->isEnabled());
        const auto shared = workflowStep(relay);
        QVERIFY(!relay.failed);
        const auto args = report(shared);
        denied(unrelated, args);
        allow(window, "No Access");
        QVERIFY(!dialog.isVisible());
        denied(relay, args);
        allow(window, "Read the Project");
        denied(relay, args);
    }

    void relayChecksExpiryWithoutRelyingOnTheSharingWindow() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(dir.path());
        Client relay(dir.path());
        relay.call("get_workflow_step");
        QVERIFY(relay.failed);
        const je::WorkflowSummary step{"review", kVersion, newId(), {{"case", "Check the second order"}}};
        auto share = je::WorkflowShare::prepare(dir.path(), newId(), step, QDateTime::currentDateTimeUtc().addSecs(2));
        QVERIFY(share && share->activate());
        const auto shared = workflowStep(relay);
        QVERIFY(!relay.failed);
        QTRY_VERIFY(!share->progress());
        denied(relay, report(shared));
    }

    void closingWhilePreparingDoesNotLeaveConsentBehind() {
        QTemporaryDir dir;
        Client headless(dir.path(), {"--headless"});
        {
            je::WorkflowShareDialog dialog(dir.path(), newId(), kVersion, newId(), templateStep());
            dialog.show();
            const Consent ui(dialog);
            QVERIFY(ui.complete());
            ui.fields->item(0)->setCheckState(Qt::Checked);
            ui.share->click();
            dialog.reject();
        }
        QVERIFY(QThreadPool::globalInstance()->waitForDone(10000));
        headless.call("get_workflow_step");
        QVERIFY(headless.failed);
    }
};

QTEST_MAIN(TestWorkflowShareDialog)
#include "test_workflow_share_dialog.moc"
