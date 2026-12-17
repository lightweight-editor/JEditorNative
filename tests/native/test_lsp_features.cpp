#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "core/TodoScan.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QtTest>

namespace {

// 伺服器回應的範例，用單引號寫、執行時換成雙引號：比滿是跳脫字元的字串好讀，
// 也不用原始字串（裡面的大括號會讓 moc 解析錯誤）
// Sample server answers written with single quotes, swapped for double quotes at run time: easier to
// read than strings full of escapes, and no raw strings, whose braces confuse moc.
const char kCodeActions[] =
    "[{'title': 'Organize imports', 'command': 'pyright.organizeimports', "
    "'arguments': ['file:///C:/a.py']}, {'title': 'Disabled', 'disabled': {'reason': 'no'}}, "
    "{'title': 'Add import os', 'kind': 'quickfix', 'isPreferred': true, "
    "'edit': {'changes': {'file:///C:/a.py': [{'range': {'start': {'line': 0, 'character': 0}, "
    "'end': {'line': 0, 'character': 0}}, 'newText': 'import os\\n'}]}}}]";

const char kSignatureHelp[] =
    "{'signatures': [{'label': 'greet(name: str, times: int = 1) -> str', "
    "'documentation': {'kind': 'plaintext', 'value': 'Say hi.'}, "
    "'parameters': [{'label': 'name: str'}, {'label': [17, 31]}]}], 'activeSignature': 0, "
    "'activeParameter': 1}";

const char kFoldingRanges[] =
    "[{'startLine': 4, 'endLine': 6}, {'startLine': 0, 'endLine': 9}, {'startLine': 4, "
    "'endLine': 8}, {'startLine': 7, 'endLine': 7}]";

const char kApplyEdit[] =
    "{'jsonrpc': '2.0', 'id': 7, 'method': 'workspace/applyEdit', "
    "'params': {'edit': {'changes': {'file:///C:/p/a.py': [{'range': {'start': {'line': 0, "
    "'character': 0}, 'end': {'line': 0, 'character': 1}}, 'newText': 'y'}]}}}}";

const char kApplyEditEmpty[] =
    "{'jsonrpc': '2.0', 'id': 8, 'method': 'workspace/applyEdit', 'params': {'edit': {}}}";

QJsonValue json(const char* text) {
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray(text).replace('\'', '"'));
    return document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
}

}  // namespace

class TestLspFeatures : public QObject {
    Q_OBJECT

private slots:
    void codeActionsArePreferredFirstWithoutDisabledOnes() {
        const QList<je::CodeActionEntry> actions = je::parseCodeActions(json(kCodeActions));
        QCOMPARE(actions.size(), 2);
        QCOMPARE(actions[0].title, QString("Add import os"));
        QVERIFY(actions[0].preferred);
        QVERIFY(actions[0].hasEdit);
        QCOMPARE(actions[0].edit.size(), 1);
        QCOMPARE(actions[0].edit.cbegin().value().first().newText, QString("import os\n"));
        QCOMPARE(actions[1].command.value("command").toString(), QString("pyright.organizeimports"));
        QVERIFY(!actions[1].hasEdit);
    }

    void signatureHelpFindsParameterSpans() {
        const je::SignatureHelpResult help = je::parseSignatureHelp(json(kSignatureHelp));
        QCOMPARE(help.signatures.size(), 1);
        const je::SignatureInfo& signature = help.signatures.first();
        QCOMPARE(signature.documentation, QString("Say hi."));
        QCOMPARE(signature.activeParameter, 1);
        QCOMPARE(signature.parameters[0], (std::pair<int, int>{6, 15}));
        QCOMPARE(signature.label.mid(17, 14), QString("times: int = 1"));
        QVERIFY(je::parseSignatureHelp(QJsonValue()).isEmpty());
    }

    void foldingRangesAreNormalised() {
        const QList<je::FoldRange> ranges = je::parseFoldingRanges(json(kFoldingRanges));
        QCOMPARE(ranges, (QList<je::FoldRange>{{0, 9}, {4, 8}}));
    }

    void indentationGivesNestedRegions() {
        const QString text = "def f():\n    x = 1\n\n    if x:\n        y()\nz = 2\n";
        QCOMPARE(je::indentationFoldRanges(text), (QList<je::FoldRange>{{0, 4}, {3, 4}}));
        QVERIFY(je::indentationFoldRanges("a\nb\n").isEmpty());
    }

    void customRegionsNestAndKeepTheirNames() {
        const QString text = "# region Setup\nx = 1\n    # region inner part\n    y = 2\n    # endregion\n# endregion\n"
                             "// region js\n// endregion\n# endregion stray\n";
        const QList<je::NamedRegion> regions = je::customRegions(text);
        QCOMPARE(regions.size(), 3);
        QCOMPARE(regions[0].range, (je::FoldRange{0, 5}));
        QCOMPARE(regions[0].name, QString("Setup"));
        QCOMPARE(regions[1].range, (je::FoldRange{2, 4}));
        QCOMPARE(regions[1].name, QString("inner part"));
        QCOMPARE(regions[2].range, (je::FoldRange{6, 7}));
    }

    void diagnosticsGoBackToJson() {
        je::Diagnostic diagnostic;
        diagnostic.range = {{1, 2}, {1, 5}};
        diagnostic.severity = je::DiagnosticSeverity::Warning;
        diagnostic.message = "unused";
        diagnostic.code = "reportUnused";
        const QJsonObject object = je::toJson(diagnostic);
        QCOMPARE(object.value("severity").toInt(), 2);
        QCOMPARE(object.value("code").toString(), QString("reportUnused"));
        QVERIFY(!object.contains("source"));
        QCOMPARE(je::parseRange(object.value("range")), diagnostic.range);
    }

    void todoMarkersCountOnlyInComments() {
        QVERIFY(je::todoPattern().match("# todo: fix").hasMatch());
        QVERIFY(!je::todoPattern().match("todolist = []").hasMatch());
        QVERIFY(je::isInComment("x = 1  # TODO later", 9));
        QVERIFY(je::isInComment("    * FIXME", 6));
        QVERIFY(!je::isInComment("print('TODO')", 7));
    }

    void applyEditRequestsAreAppliedThenAnswered() {
        je::LspClient client;
        QList<QHash<QString, QList<je::LspTextEdit>>> received;
        connect(&client, &je::LspClient::workspaceEditRequested, this,
                [&received](const je::WorkspaceEdits& edits, const je::WorkspaceEditReply& reply) {
                    received.append(edits);
                    reply(true);
                });
        QSignalSpy sent(&client, &je::LspClient::messageSent);
        client.processMessage(json(kApplyEdit)
                                  .toObject());
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.first().cbegin().value().first().newText, QString("y"));
        QCOMPARE(sent.size(), 1);
        const QJsonObject reply = sent.first().first().toJsonObject();
        QCOMPARE(reply.value("id").toInt(), 7);
        QVERIFY(reply.value("result").toObject().value("applied").toBool());
    }

    void pendingWorkspaceChangesDoNotReportSuccessBeforeDiskWritesFinish() {
        je::LspClient client;
        QSignalSpy sent(&client, &je::LspClient::messageSent);
        je::WorkspaceEditReply done;
        connect(&client, &je::LspClient::workspaceEditRequested, this,
                [&](const je::WorkspaceEdits&, const je::WorkspaceEditReply& reply) { done = reply; });
        client.processMessage(json(kApplyEdit).toObject());
        QTRY_VERIFY(done);
        QVERIFY(sent.isEmpty());
        done(false);
        done(true);
        QCOMPARE(sent.size(), 1);
        QVERIFY(!sent.first().first().toJsonObject().value("result").toObject().value("applied").toBool());
    }

    void applyEditWithoutAListenerIsDeclined() {
        je::LspClient client;
        QSignalSpy sent(&client, &je::LspClient::messageSent);
        client.processMessage(json(kApplyEditEmpty)
                                  .toObject());
        QCOMPARE(sent.size(), 1);
        QVERIFY(!sent.first().first().toJsonObject().value("result").toObject().value("applied").toBool());
    }
};

QTEST_GUILESS_MAIN(TestLspFeatures)
#include "test_lsp_features.moc"
