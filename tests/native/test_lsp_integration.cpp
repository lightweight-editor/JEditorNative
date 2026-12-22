// 用真正的語言伺服器走一遍協定；找不到伺服器時跳過。
// The protocol against a real language server; skipped when none can be found.
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "core/LspNavigation.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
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
        const QString ty = qEnvironmentVariable("JEDITOR_TEST_TY");
        const QStringList command = !ty.isEmpty() ? QStringList{ty, "server"} : je::resolveServerCommand(je::defaultServerCandidates("python"), [](const QString& program) {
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
        QObject scope;
        connect(client_, &je::LspClient::diagnosticsPublished, &scope, [this, &found](const QString& path, const QJsonArray& array) {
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

    void workspaceSymbolsFindTheFunction() {
        if (!client_->supports("workspaceSymbolProvider")) {
            QSKIP("the server offers no workspace symbols");
        }
        const QList<je::WorkspaceSymbolEntry> symbols = je::parseWorkspaceSymbols(waitFor("workspace/symbol", QJsonObject{{"query", "greet"}}));
        QVERIFY(std::any_of(symbols.cbegin(), symbols.cend(), [](const je::WorkspaceSymbolEntry& symbol) { return symbol.name == "greet"; }));
    }

    void callHierarchyFindsTheCaller() {
        if (!client_->supports("callHierarchyProvider")) {
            QSKIP("the server offers no call hierarchy");
        }
        const QList<je::HierarchyItem> roots = je::parseHierarchyItems(waitFor("textDocument/prepareCallHierarchy", at(0, 5)));
        QCOMPARE(roots.size(), 1);
        QCOMPARE(roots.first().name, QString("greet"));
        const QList<je::HierarchyItem> callers =
            je::parseHierarchyCalls(waitFor("callHierarchy/incomingCalls", QJsonObject{{"item", roots.first().raw}}), true);
        QVERIFY(!callers.isEmpty());
    }

    void packagesComeFromTheChosenInterpreter() {
        const QString ty = qEnvironmentVariable("JEDITOR_TEST_TY");
        if (ty.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_TY to check the interpreter with ty");
        }
        // 專案外的虛擬環境，裡面有一個套件 / A virtual environment outside the project, holding one package.
        QTemporaryDir files;
        const auto write = [&files](const QString& name, const QByteArray& text) {
            QFile file(files.filePath(name));
            return QDir().mkpath(QFileInfo(file).path()) && file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
        };
        QVERIFY(write("base/python.exe", "") && write("base/bin/python", ""));
        QVERIFY(write("env/pyvenv.cfg", "home = " + files.filePath("base").toUtf8() + "\nversion_info = 3.12.0\n"));
        QVERIFY(write("env/Scripts/python.exe", "") && write("env/bin/python", ""));
        QVERIFY(write("env/Lib/site-packages/brewery.py", "beans = 1\n") && write("env/lib/python3.12/site-packages/brewery.py", "beans = 1\n"));
        const QByteArray source = "import brewery\n\nprint(brewery.beans)\n";
        QVERIFY(write("project/main.py", source));
        for (const bool shared : {false, true}) {
            je::LspClient client;
            client.setConfiguration(shared ? je::pythonServerConfiguration(je::venvPython(files.filePath("env"))) : QJsonObject());
            QSignalSpy published(&client, &je::LspClient::diagnosticsPublished);
            QVERIFY(client.start({ty, "server"}, files.filePath("project")));
            client.notify("textDocument/didOpen",
                          QJsonObject{{"textDocument", QJsonObject{{"uri", je::pathToUri(files.filePath("project/main.py"))},
                                                                   {"languageId", "python"}, {"version", 1},
                                                                   {"text", QString::fromUtf8(source)}}}});
            QTRY_VERIFY_WITH_TIMEOUT(!published.isEmpty(), kServerTimeoutMs);
            // 先停止，暫存資料夾才刪得掉 / Stopped first, so the temporary folder can be removed.
            QSignalSpy stopped(&client, &je::LspClient::stopped);
            client.stop();
            QVERIFY(!stopped.isEmpty() || stopped.wait(kServerTimeoutMs));
            QCOMPARE(published.last().at(1).toJsonArray().isEmpty(), shared);
        }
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
