// 用真正的語言伺服器走一遍協定；找不到伺服器時跳過。
// The protocol against a real language server; skipped when none can be found.
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "core/LspTypes.h"

#include <QFile>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

namespace {

constexpr int kServerTimeoutMs = 60000;

const char* const kSource =
    "def greet(name):\n"
    "    return name\n"
    "\n"
    "greet('x')\n"
    "gr\n"
    "print(undefined_name)\n";

}  // namespace

class TestLspIntegration : public QObject {
    Q_OBJECT

private:
    QTemporaryDir dir_;
    je::LspClient* client_ = nullptr;
    QString path_;

    QJsonValue waitFor(const QString& method, const QJsonObject& params) {
        QJsonValue answer;
        bool done = false;
        client_->request(method, params, this, [&answer, &done](const QJsonValue& result, const QJsonObject&) {
            answer = result;
            done = true;
        });
        if (!QTest::qWaitFor([&done] { return done; }, kServerTimeoutMs)) {
            qWarning("no answer to %s", qPrintable(method));
        }
        return answer;
    }

    QJsonObject at(int line, int character) const {
        return {{"textDocument", QJsonObject{{"uri", je::pathToUri(path_)}}},
                {"position", je::toJson(je::LspPosition{line, character})}};
    }

private slots:
    void initTestCase() {
        const QStringList command = je::resolveServerCommand(je::defaultServerCandidates("python"), [](const QString& program) {
            return je::findProgram(program, {});
        });
        if (command.isEmpty()) {
            QSKIP("no Python language server on PATH");
        }
        path_ = dir_.filePath("mod.py");
        QFile file(path_);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(kSource);
        file.close();
        client_ = new je::LspClient(this);
        QSignalSpy ready(client_, &je::LspClient::ready);
        QVERIFY(client_->start(command, dir_.path()));
        QVERIFY(ready.wait(kServerTimeoutMs));
        client_->notify("textDocument/didOpen",
                        QJsonObject{{"textDocument", QJsonObject{{"uri", je::pathToUri(path_)}, {"languageId", "python"},
                                                                 {"version", 1}, {"text", QString::fromUtf8(kSource)}}}});
    }

    void diagnosticsArriveForTheOpenFile() {
        QList<je::Diagnostic> found;
        connect(client_, &je::LspClient::diagnosticsPublished, this, [this, &found](const QString& path, const QJsonArray& array) {
            if (je::pathKey(path) == je::pathKey(path_)) {
                found = je::parseDiagnostics(array);
            }
        });
        QVERIFY(QTest::qWaitFor([&found] { return !found.isEmpty(); }, kServerTimeoutMs));
        const bool mentionsName = std::any_of(found.cbegin(), found.cend(), [](const je::Diagnostic& diagnostic) {
            return diagnostic.message.contains("undefined_name");
        });
        QVERIFY(mentionsName);
    }

    void completionOffersTheFunction() {
        QJsonObject params = at(4, 2);
        params.insert("context", QJsonObject{{"triggerKind", 1}});
        const QList<je::CompletionEntry> entries = je::parseCompletions(waitFor("textDocument/completion", params));
        const bool offered = std::any_of(entries.cbegin(), entries.cend(),
                                         [](const je::CompletionEntry& entry) { return entry.label == "greet"; });
        QVERIFY(offered);
    }

    void definitionPointsAtTheDef() {
        const QList<je::LspLocation> locations = je::parseLocations(waitFor("textDocument/definition", at(3, 1)));
        QVERIFY(!locations.isEmpty());
        QCOMPARE(je::pathKey(locations.first().path), je::pathKey(path_));
        QCOMPARE(locations.first().range.start.line, 0);
    }

    void hoverDescribesTheFunction() {
        QVERIFY(je::parseHoverText(waitFor("textDocument/hover", at(3, 1))).contains("greet"));
    }

    void renameEditsEveryUse() {
        QJsonObject params = at(0, 5);
        params.insert("newName", "welcome");
        const QHash<QString, QList<je::LspTextEdit>> edits = je::parseWorkspaceEdit(waitFor("textDocument/rename", params));
        QCOMPARE(edits.size(), 1);
        const QString renamed = je::applyTextEdits(QString::fromUtf8(kSource), edits.cbegin().value());
        QVERIFY(renamed.startsWith("def welcome(name):"));
        QVERIFY(renamed.contains("\nwelcome('x')\n"));
    }

    void signatureHelpNamesTheParameter() {
        if (!client_->supports("signatureHelpProvider")) {
            QSKIP("the server offers no signature help");
        }
        QJsonObject params = at(3, 6);
        params.insert("context", QJsonObject{{"triggerKind", 1}, {"isRetrigger", false}});
        const je::SignatureHelpResult help = je::parseSignatureHelp(waitFor("textDocument/signatureHelp", params));
        QVERIFY(!help.isEmpty());
        const je::SignatureInfo& signature = help.signatures[help.activeSignature];
        QVERIFY(signature.label.contains("name"));
        QCOMPARE(signature.activeParameter, 0);
        const auto [start, end] = signature.parameters.value(0);
        QVERIFY(signature.label.mid(start, end - start).startsWith("name"));
    }

    void codeActionsAnswerWithAList() {
        if (!client_->supports("codeActionProvider")) {
            QSKIP("the server offers no code actions");
        }
        const QJsonObject params{{"textDocument", QJsonObject{{"uri", je::pathToUri(path_)}}},
                                 {"range", je::toJson(je::LspRange{{5, 6}, {5, 20}})},
                                 {"context", QJsonObject{{"diagnostics", QJsonArray{}}, {"triggerKind", 1}}}};
        const QJsonValue result = waitFor("textDocument/codeAction", params);
        QVERIFY(result.isArray() || result.isNull());
        for (const je::CodeActionEntry& action : je::parseCodeActions(result)) {
            QVERIFY(!action.title.isEmpty());
        }
    }

    void foldingRangesCoverTheFunction() {
        if (!client_->supports("foldingRangeProvider")) {
            QSKIP("the server offers no folding ranges");
        }
        const QJsonObject params{{"textDocument", QJsonObject{{"uri", je::pathToUri(path_)}}}};
        const QList<je::FoldRange> ranges = je::parseFoldingRanges(waitFor("textDocument/foldingRange", params));
        QVERIFY(ranges.contains(je::FoldRange{0, 1}));
    }

    void cleanupTestCase() {
        if (client_ != nullptr) {
            QSignalSpy stopped(client_, &je::LspClient::stopped);
            client_->stop();
            QVERIFY(stopped.wait(kServerTimeoutMs));
            QCOMPARE(stopped.first().first().toBool(), false);
        }
    }
};

QTEST_GUILESS_MAIN(TestLspIntegration)
#include "test_lsp_integration.moc"
