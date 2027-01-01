#include "core/McpProtocol.h"
#include "core/McpWorkflow.h"
#include "core/Settings.h"

#include "McpWorkflowFixture.h"

#include <QSaveFile>
#include <QTemporaryDir>

using namespace mcp_fixture;

namespace {

constexpr int kLifetimeSeconds = 90;

je::WorkflowSummary summary() {
    return {"review", QString(64, 'a'), newId(), {{"@goal", "Review [input]"}, {"case", "Add a regression test"}}};
}

auto prepare(const QString& root, const je::WorkflowSummary& step, int seconds = kLifetimeSeconds) {
    return je::WorkflowShare::prepare(root, newId(), step, QDateTime::currentDateTimeUtc().addSecs(seconds));
}

QByteArray rpc(const QJsonObject& arguments) {
    const auto message = request("tools/call", 1, {{"name", "report_workflow_progress"}, {"arguments", arguments}});
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

QString recordPath(const QString& attempt) {
    const QDir directory(je::configDirectory() + "/workflow-shares");
    for (const auto& name : directory.entryList({"*.json"}, QDir::Files)) {
        QFile file(directory.filePath(name));
        if (file.open(QIODevice::ReadOnly) && file.readAll().contains(attempt.toUtf8())) return file.fileName();
    }
    return {};
}

void replace(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
    QVERIFY(file.commit());
}

void rejected(Client& client, const QJsonObject& arguments) {
    const auto reply = client.ask("tools/call", {{"name", "report_workflow_progress"}, {"arguments", arguments}});
    QVERIFY(reply.value("result").toObject().value("isError").toBool()
            || reply.value("error").toObject().value("code").toInt() == -32602);
}

}  // namespace

class TestMcpWorkflow : public QObject {
    Q_OBJECT

private slots:
    void discoveryHasTheSameLimitsInBothModes() {
        for (const auto mode : {je::McpMode::Headless, je::McpMode::Editor}) {
            QCOMPARE(je::mcpTools(je::McpAccess::Off, mode).size(), 0);
            QCOMPARE(je::mcpTools(je::McpAccess::Read, mode).size(), 17);
            QCOMPARE(je::mcpTools(je::McpAccess::Run, mode).size(), 26);
            QCOMPARE(je::mcpTools(je::McpAccess::Change, mode).size(), 27);
            QStringList found;
            for (const auto entry : je::mcpTools(je::McpAccess::Read, mode)) {
                const auto tool = entry.toObject();
                const auto name = tool.value("name").toString();
                if (!name.contains("workflow")) continue;
                found.append(name);
                QCOMPARE(tool.value("inputSchema").toObject().value("additionalProperties"), QJsonValue(false));
                QCOMPARE(tool.value("annotations").toObject().value("readOnlyHint").toBool(), name == "get_workflow_step");
            }
            QCOMPARE(found, QStringList({"get_workflow_step", "report_workflow_progress"}));
        }
    }

    void previewWithholdsUnsafeText() {
        QCOMPARE(je::workflowShareText("Check {{input.focus}} again"), QString("Check [input] again"));
        QCOMPARE(je::workflowShareText("核對訂單 🎯"), QString("核對訂單 🎯"));
        QCOMPARE(je::workflowShareText("Refund $100"), QString("Refund $100"));
        const QStringList unsafe{"\n", "a\nb", "a\u202eb", "a\x01", "  ", "password=example", "TOKEN: example", "file:///tmp/a",
                                 "Use C:\\local\\data", "Use ~/data", "$HOME", "See /home/user/file", "UNC \\\\host\\path", "{{input.unknown",
                                 "Use ${HOME}/file", "https://name:example@host", "本機路徑：/Users/Someone", "See ~\\folder",
                                 "See `/var/private`", QString(1025, 'x')};
        for (const auto& text : unsafe) {
            QVERIFY2(je::workflowShareText(text).isEmpty(), qPrintable(text));
        }
        QTemporaryDir dir;
        auto step = summary();
        step.items[0].text = "TOKEN: example";
        QVERIFY(!prepare(dir.path(), step));
        step.items = {{"duplicate", "one"}, {"duplicate", "two"}};
        QVERIFY(!prepare(dir.path(), step));
        step.items.clear();
        QVERIFY(!prepare(dir.path(), step));
        QVERIFY(!prepare(dir.path(), summary(), -1));
        QVERIFY(!prepare(QString(), summary()));
        QVERIFY(!prepare(je::configDirectory(), summary()));
    }

    void nothingUntilConsentAndNothingAfterRevocation() {
        QTemporaryDir dir;
        const auto root = dir.path();
        Client client(root, {"--headless"});
        auto share = prepare(root, summary());
        QVERIFY(share);
        const auto absent = client.call("get_workflow_step");
        QVERIFY(client.failed);
        QVERIFY(!absent.contains("Review [input]"));
        QVERIFY(share->activate());
        const auto shared = workflowStep(client);
        QVERIFY(!client.failed);
        QCOMPARE(shared["step_id"].toString(), QString("review"));
        QCOMPARE(shared["items"].toArray().size(), 2);
        const auto request = QJsonObject{{"name", "get_workflow_step"}};
        const auto result = client.ask("tools/call", request).value("result").toObject();
        QCOMPARE(result.value("structuredContent").toObject(), shared);
        auto arguments = report(shared);
        QVERIFY(!prepare(root, summary()));
        Client disabled(root, {"--headless", "--access", "off"});
        denied(disabled, arguments);
        QVERIFY(QDir(root).mkdir("nested"));
        Client child(root, {"--headless", "--project", "nested"});
        denied(child, arguments);
        client.call("report_workflow_progress", arguments);
        QVERIFY(!client.failed);
        share->revoke();
        denied(client, arguments);
        QVERIFY(!share->activate());
        QVERIFY(!share->progress());
    }

    void aFullSelectionKeepsUnicodeIntact() {
        QTemporaryDir dir;
        const auto target = QStringLiteral("🎯");
        const auto text = target.repeated(1024);
        auto step = summary();
        step.items = {{"@goal", text}};
        for (int i = 1; i <= 33; ++i) step.items.append({QStringLiteral("case-%1").arg(i), text});
        QVERIFY(!prepare(dir.path(), step));
        step.items.removeLast();
        auto share = prepare(dir.path(), step);
        QVERIFY(share && share->activate());
        Client client(dir.path(), {"--headless"});
        const auto shared = workflowStep(client);
        QVERIFY(!client.failed);
        const auto items = shared.value("items").toArray();
        QCOMPARE(items.size(), 33);
        QCOMPARE(items.last().toObject().value("text").toString(), text);
        auto args = report(shared, 32);
        args.insert("note", target.repeated(200));
        client.call("report_workflow_progress", args);
        QVERIFY(!client.failed);
        const auto rows = share->progress();
        QVERIFY(rows && rows->size() == 1);
        QCOMPARE(rows->first().note, target.repeated(200));
    }

    void unrelatedVersionsAreNeverInterchangeable() {
        QTemporaryDir dir;
        const auto root = dir.path();
        Client client(root, {"--headless"});
        auto step = summary();
        QJsonObject old;
        for (int round = 0; round < 4; ++round) {
            if (round == 2) step.version = QString(64, 'b');
            if (round == 3) step.attemptId = newId();
            auto share = prepare(root, step);
            QVERIFY(share && share->activate());
            const auto shared = workflowStep(client);
            QCOMPARE(shared["version"].toString(), step.version);
            QCOMPARE(shared["attempt_id"].toString(), step.attemptId);
            if (!old.isEmpty()) rejected(client, old);
            const auto valid = report(shared);
            for (const auto* field : {"step_id", "version", "share_id", "attempt_id", "item_id"}) {
                auto args = valid;
                args.insert(field, field == QByteArray("version") ? QString(64, 'f') : newId());
                rejected(client, args);
            }
            const auto pending = share->progress();
            QVERIFY(pending && pending->isEmpty());
            client.call("report_workflow_progress", valid);
            QVERIFY(!client.failed);
            old = valid;
            share->revoke();
            denied(client, old);
        }
    }

    void twoClientsReportWithoutOverwritingOrDuplicating() {
        QTemporaryDir dir;
        const auto root = dir.path();
        auto share = prepare(root, summary());
        QVERIFY(share && share->activate());
        Client first(root, {"--headless"});
        Client second(root, {"--headless"});
        const auto shared = workflowStep(first);
        QCOMPARE(workflowStep(second), shared);
        auto arguments = report(shared);
        arguments.insert("note", "Checking the edge case");
        const auto receipt = first.call("report_workflow_progress", arguments);
        QVERIFY(!first.failed);
        QCOMPARE(second.call("report_workflow_progress", arguments), receipt);
        QVERIFY(!second.failed);
        auto conflict = arguments;
        conflict.insert("status", "blocked");
        rejected(second, conflict);
        const auto refreshed = workflowStep(second);
        QCOMPARE(report(refreshed)["revision"].toInt(), 1);
        QCOMPARE(report(refreshed, 1)["revision"].toInt(), 0);
        QVERIFY(!QJsonDocument(refreshed).toJson().contains("Checking the edge case"));
        first.call("report_workflow_progress", report(shared, 1));
        QVERIFY(!first.failed);
        const auto reports = share->progress();
        QVERIFY(reports);
        QCOMPARE(reports->size(), 2);
        QCOMPARE(reports->first().note, QString("Checking the edge case"));
        conflict.insert("revision", 1);
        second.call("report_workflow_progress", conflict);
        QVERIFY(!second.failed);
        rejected(first, arguments);
        const auto current = share->progress();
        QVERIFY(current && current->size() == 2);
        QCOMPARE(current->first().status, QString("blocked"));
        QCOMPARE(current->first().revision, 2);
        share->revoke();
        denied(first, arguments);
        denied(second, conflict);
    }

    void concurrentWritersUseTheSameRevision() {
        QTemporaryDir dir;
        auto share = prepare(dir.path(), summary());
        QVERIFY(share && share->activate());
        Client observer(dir.path(), {"--headless"});
        const auto shared = workflowStep(observer);
        QVERIFY(!observer.failed);
        QProcess first;
        QProcess second;
        for (auto* client : {&first, &second}) {
            client->start(JEDITOR_MCP_HELPER, {"--headless", "--project", dir.path()});
            QVERIFY(client->waitForStarted());
        }
        for (int index : {0, 1}) {
            const auto args = report(shared, index);
            auto other = args;
            if (index == 1) other.insert("status", "blocked");
            first.write(rpc(args));
            second.write(rpc(other));
            QTRY_VERIFY_WITH_TIMEOUT(first.canReadLine() && second.canReadLine(), Client::kStopMs);
            const auto a = QJsonDocument::fromJson(first.readLine()).object().value("result").toObject();
            const auto b = QJsonDocument::fromJson(second.readLine()).object().value("result").toObject();
            QVERIFY(!a.isEmpty() && !b.isEmpty());
            if (index == 0) {
                QCOMPARE(a, b);
                QVERIFY(!a.value("isError").toBool());
            } else {
                QVERIFY(a.value("isError").toBool() != b.value("isError").toBool());
            }
            const auto rows = share->progress();
            QVERIFY(rows && rows->size() == index + 1);
            QCOMPARE(rows->at(index).revision, 1);
        }
        for (auto* client : {&first, &second}) {
            client->closeWriteChannel();
            QVERIFY(client->waitForFinished(Client::kStopMs));
            QCOMPARE(client->exitCode(), 0);
        }
    }

    void aChangedOrReplayedFileIsNotConsent() {
        QTemporaryDir dir;
        const auto step = summary();
        auto share = prepare(dir.path(), step);
        QVERIFY(share && share->activate());
        Client client(dir.path(), {"--headless"});
        const auto shared = workflowStep(client);
        QVERIFY(!client.failed);
        const auto arguments = report(shared);
        const auto path = recordPath(step.attemptId);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto original = file.readAll();
        file.close();
        const auto modified = QByteArray(original).replace("Review [input]", "Changed");
        QVERIFY(modified != original);
        for (const auto& bytes : {modified, QByteArray("{}"), QByteArray(300 * 1024, 'x')}) {
            replace(path, bytes);
            denied(client, arguments);
            QVERIFY(!share->progress());
        }
        replace(path, original);
        QCOMPARE(workflowStep(client), shared);
        share->revoke();
        auto replacement = prepare(dir.path(), summary());
        QVERIFY(replacement && replacement->activate());
        replace(path, original);
        denied(client, arguments);
        QVERIFY(!replacement->progress());
    }

    void copyingToAnotherSettingsFolderDoesNotCarryConsent() {
        QTemporaryDir project;
        QTemporaryDir otherSettings;
        const auto step = summary();
        const auto share = prepare(project.path(), step);
        QVERIFY(share && share->activate());
        Client first(project.path(), {"--headless"});
        const auto shared = workflowStep(first);
        QVERIFY(!first.failed);
        const auto path = recordPath(step.attemptId);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QDir(otherSettings.path()).mkdir("workflow-shares"));
        replace(otherSettings.filePath("workflow-shares/" + QFileInfo(file).fileName()), file.readAll());
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("JEDITOR_CONFIG_DIR", otherSettings.path());
        Client isolated(project.path(), {"--headless"}, environment);
        denied(isolated, report(shared));
    }

    void noAdditionalOperationsOrUncheckedFields() {
        QTemporaryDir dir;
        const auto root = dir.path();
        auto share = prepare(root, summary());
        QVERIFY(share && share->activate());
        Client client(root, {"--headless", "--access", "change"});
        const auto shared = workflowStep(client);
        const auto valid = report(shared);
        const auto extra = QJsonObject{{"name", "get_workflow_step"}, {"arguments", QJsonObject{{"project", "parent"}}}};
        QCOMPARE(client.ask("tools/call", extra).value("error").toObject().value("code").toInt(), -32602);
        client.call("report_progress", {{"note", "The review is done"}, {"ready_for_review", true}});
        QVERIFY(!client.failed);
        const auto ordinary = share->progress();
        QVERIFY(ordinary && ordinary->isEmpty());
        const QJsonObject bad{{"note", "password=example"}, {"permission", "change"}, {"accepted", true}, {"status", "accepted"},
                              {"path", "a"}, {"command", "unused"}, {"revision", -1}, {"run", true}};
        for (auto it = bad.begin(); it != bad.end(); ++it) {
            auto changed = valid;
            changed.insert(it.key(), it.value());
            rejected(client, changed);
        }
        for (const auto& key : valid.keys()) {
            auto missing = valid;
            missing.remove(key);
            rejected(client, missing);
        }
        auto changed = valid;
        changed.insert("note", QString(201, 'a'));
        rejected(client, changed);
        const auto records = share->progress();
        QVERIFY(records && records->isEmpty());
        je::openSettings()->setValue(je::projectKey(root, "mcpAccess"), "off");
        denied(client, valid);
        share->revoke();
        QVERIFY(!prepare(root, summary()));
    }

    void droppingTheOwnerDeletesTheSnapshot() {
        QTemporaryDir dir;
        Client client(dir.path(), {"--headless"});
        const auto step = summary();
        auto share = prepare(dir.path(), step);
        QVERIFY(share && share->activate());
        const auto shared = workflowStep(client);
        QVERIFY(!client.failed);
        const auto path = recordPath(step.attemptId);
        QVERIFY(!path.isEmpty());
        share.reset();
        denied(client, report(shared));
        QTRY_VERIFY(!QFileInfo::exists(path));
        QVERIFY(QDir(dir.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty());
    }

    void aShareExpiresWithoutAnEditorTimer() {
        QTemporaryDir dir;
        Client client(dir.path(), {"--headless"});
        QVERIFY(client.ask("ping").contains("result"));
        auto share = prepare(dir.path(), summary(), 2);
        QVERIFY(share && share->activate());
        const auto shared = workflowStep(client);
        QVERIFY(!client.failed);
        QTRY_VERIFY(!share->progress());
        denied(client, report(shared));
    }
};

QTEST_GUILESS_MAIN(TestMcpWorkflow)
#include "test_mcp_workflow.moc"
