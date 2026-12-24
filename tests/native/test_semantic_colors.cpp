// 語意上色與整個專案的診斷：標記的解碼、隨編輯移動、疊在語法上色上的結果，以及沒有開啟的檔案的問題。
// Semantic colours and whole-project problems: decoding tokens, moving them with edits, the colours laid over syntax
// highlighting, and problems in files that are not open.
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/SemanticTokens.h"
#include "core/Settings.h"
#include "syntax/SemanticHighlighter.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/SemanticColors.h"
#include "ui/Theme.h"

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QtTest>

#include <memory>

namespace {

constexpr int kServerTimeoutMs = 30000;
const je::SemanticLegend kLegend{{"namespace", "class", "parameter", "variable", "function", "selfParameter", "keyword"},
                                 {"definition", "readonly"}, true, true};

QJsonObject tokens(const QList<int>& data) {
    QJsonArray array;
    for (const int value : data) {
        array.append(value);
    }
    return {{"data", array}};
}

QList<je::SemanticToken> onLine(const je::SemanticTokenMap& map, int line) {
    const auto found = map.line(line);
    return {found.begin(), found.end()};
}

QColor colourAt(const je::CodeEditor& editor, int line, int column) {
    const QTextBlock block = editor.document()->findBlockByNumber(line);
    for (const QTextLayout::FormatRange& range : block.layout()->formats()) {
        if (column >= range.start && column < range.start + range.length) {
            return range.format.foreground().color();
        }
    }
    return {};
}

QColor styleColour(je::TokenStyle style) {
    return je::currentTheme().tokens[static_cast<std::size_t>(style)].foreground().color();
}

}  // namespace

class TestSemanticColors : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        // Monokai 的參數、類別與變數顏色都不同，看得出疊上去的結果 / Monokai gives parameters, classes and variables different colours.
        je::ThemeManager::instance().setColorScheme("monokai");
    }

    void tokensAreDecodedWithTheirKinds() {
        const auto found = je::decodeSemanticTokens(tokens({0, 4, 5, 2, 1, 0, 7, 3, 3, 2, 2, 0, 4, 6, 0, 0, 5, 3, 5, 0}), kLegend);
        const QList<je::SemanticToken> expected{{0, 4, 5, je::SemanticKind::Parameter},
                                                {0, 11, 3, je::SemanticKind::Constant},
                                                {2, 5, 3, je::SemanticKind::Self}};
        QCOMPARE(found, expected);
        QVERIFY(je::decodeSemanticTokens(tokens({0, 1, 2}), kLegend).isEmpty());
        QCOMPARE(je::decodeSemanticTokens(tokens({0, 0, 1, 1, 0, -4, 0, 1, 1, 0}), kLegend).size(), 1);
        QVERIFY(je::decodeSemanticTokens(tokens({0, 0, 1, 99, 0}), kLegend).isEmpty());
        QVERIFY(je::decodeSemanticTokens(QJsonValue(), kLegend).isEmpty());
    }

    void theLegendComesFromTheCapabilities() {
        const QJsonObject legend{{"tokenTypes", QJsonArray{"class"}}, {"tokenModifiers", QJsonArray{"readonly"}}};
        const auto parsed = je::parseSemanticLegend({{"semanticTokensProvider", QJsonObject{{"legend", legend}, {"full", QJsonObject{{"delta", true}}}}}});
        QVERIFY(parsed.isValid() && parsed.full && !parsed.range);
        QVERIFY(!je::parseSemanticLegend({}).isValid());
    }

    void tokensMoveWithEdits() {
        je::SemanticTokenMap map;
        map.replace(0, 9, {{1, 0, 3, je::SemanticKind::Type}, {1, 8, 4, je::SemanticKind::Parameter}, {3, 2, 5, je::SemanticKind::Function}});
        // 在名稱裡打字，名稱變長，後面的往右 / Typing inside a name makes it longer and pushes the rest right.
        map.applyEdit({1, 2}, {1, 2}, {1, 4});
        QCOMPARE(onLine(map, 1), (QList<je::SemanticToken>{{1, 0, 5, je::SemanticKind::Type}, {1, 10, 4, je::SemanticKind::Parameter}}));
        // 在上面插入一行 / A line inserted above.
        map.applyEdit({0, 0}, {0, 0}, {1, 0});
        QVERIFY(onLine(map, 1).isEmpty());
        QCOMPARE(onLine(map, 4), (QList<je::SemanticToken>{{4, 2, 5, je::SemanticKind::Function}}));
        // 在一行中間按 Enter，後半段換到下一行 / Enter in the middle moves the rest to the next line.
        map.applyEdit({2, 8}, {2, 8}, {3, 0});
        QCOMPARE(onLine(map, 3), (QList<je::SemanticToken>{{3, 2, 4, je::SemanticKind::Parameter}}));
        // 選取後換掉，被蓋住的標記消失 / Replacing a selection drops the tokens it covered.
        map.applyEdit({2, 0}, {3, 1}, {2, 1});
        QCOMPARE(onLine(map, 2), (QList<je::SemanticToken>{{2, 2, 4, je::SemanticKind::Parameter}}));
    }

    void onlyChangedLinesAreReported() {
        je::SemanticTokenMap map;
        const je::SemanticToken first{0, 0, 1, je::SemanticKind::Type};
        const je::SemanticToken second{4, 0, 1, je::SemanticKind::Type};
        QCOMPARE(map.replace(0, 9, {first, second}), (QList<int>{0, 4}));
        QVERIFY(map.replace(0, 9, {first, second}).isEmpty());
        QCOMPARE(map.replace(3, 9, {}), QList<int>{4});
        QCOMPARE(onLine(map, 0), QList<je::SemanticToken>{first});
    }

    void wholeProjectChecksAreAskedForByName() {
        const QJsonObject config = je::pythonServerConfiguration({}, true);
        QCOMPARE(config.value("ty").toObject().value("diagnosticMode").toString(), QString("workspace"));
        QCOMPARE(config.value("basedpyright.analysis").toObject().value("diagnosticMode").toString(), QString("workspace"));
        QVERIFY(je::pythonServerConfiguration({}).isEmpty());
    }

    void namesTakeTheServersColours() {
        // def area(Size):\n    return Size    —— 語法把大寫開頭的名稱當成類別 / syntax takes the capitalised name for a class.
        Project project(QJsonObject{{"textDocument/semanticTokens/full", tokens({0, 4, 4, 4, 1, 0, 5, 4, 2, 1, 1, 11, 4, 2, 0})}});
        if (!project.usable) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::LspManager manager;
        manager.setProjectRoot(project.dir.path());
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(project.write("main.py", "def area(Size):\n    return Size\n"), nullptr));
        je::EditorLsp link(&editor, &manager);
        je::SemanticColors colours(&editor, &link);
        const QColor parameter = styleColour(je::TokenStyle::Parameter);
        QVERIFY(parameter != styleColour(je::TokenStyle::Type) && parameter != styleColour(je::TokenStyle::Variable));
        QTRY_COMPARE_WITH_TIMEOUT(colourAt(editor, 1, 11), parameter, kServerTimeoutMs);
        QCOMPARE(colourAt(editor, 0, 9), parameter);
        QCOMPARE(colourAt(editor, 0, 0), styleColour(je::TokenStyle::Keyword));
        // 編輯後、新的回答到之前，顏色跟著名稱走 / After an edit and before the next answer the colours follow the names.
        QTextCursor cursor(editor.document());
        cursor.insertText("# note\n");
        QCOMPARE(colourAt(editor, 2, 11), parameter);
        colours.setEnabled(false);
        QVERIFY(colourAt(editor, 2, 11) != parameter);
    }

    void problemsInUnopenedFilesAreListed() {
        const QString path = QDir(config_.path()).filePath("other.py");
        const QJsonObject problem{{"message", "wrong type"}, {"severity", 1}, {"range", je::toJson(je::LspRange{{1, 0}, {1, 4}})}};
        const QJsonObject report{{"kind", "full"}, {"uri", je::pathToUri(path)}, {"resultId", "1"}, {"items", QJsonArray{problem}}};
        Project project(QJsonObject{{"workspace/diagnostic", QJsonObject{{"items", QJsonArray{report}}}}});
        if (!project.usable) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::LspManager manager;
        manager.setProjectRoot(project.dir.path());
        QVERIFY(manager.clientFor("python"));
        QTRY_VERIFY_WITH_TIMEOUT(manager.clientFor("python")->isReady(), kServerTimeoutMs);
        QTest::qWait(200);
        QVERIFY(manager.diagnosedPaths().isEmpty());
        manager.setChecksWholeProject(true);
        const auto off = qScopeGuard([&manager] { manager.setChecksWholeProject(false); });
        QTRY_COMPARE_WITH_TIMEOUT(manager.diagnostics(path).size(), 1, kServerTimeoutMs);
        QCOMPARE(manager.diagnostics(path).first().message, QString("wrong type"));
        // 開著的檔案以伺服器推送的為準，關掉後又看得到 / An open file counts what the server pushes; the result is back after closing.
        const QJsonObject document{{"uri", je::pathToUri(path)}, {"languageId", "python"}, {"version", 1}, {"text", ""}};
        manager.clientFor("python")->notify("textDocument/didOpen", QJsonObject{{"textDocument", document}});
        QVERIFY(manager.diagnostics(path).isEmpty());
        manager.clientFor("python")->notify("textDocument/didClose", QJsonObject{{"textDocument", document}});
        QCOMPARE(manager.diagnostics(path).size(), 1);
        manager.setChecksWholeProject(false);
        QVERIFY(manager.diagnostics(path).isEmpty());
    }

    // 關掉分頁時，語言伺服器的連線在編輯器解構到一半才結束，不能再回頭改那個編輯器
    // Closing a tab ends the language server link halfway through the editor's destruction, so the link must not reach
    // back into that editor.
    void closingAnEditorDoesNotReachBackIntoIt() {
        Project project({});
        if (!project.usable) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::LspManager manager;
        manager.setProjectRoot(project.dir.path());
        auto editor = std::make_unique<je::CodeEditor>();
        QVERIFY(editor->loadFile(project.write("main.py", "value = 1\n"), nullptr));
        const auto* link = new je::EditorLsp(editor.get(), &manager);
        QTRY_VERIFY_WITH_TIMEOUT(link->sessionGeneration() > 0, kServerTimeoutMs);
        // 留一份路徑，解構後的字串內容才還在，錯誤每次都會重現 / A copy keeps the path's text alive after the editor's own
        // string is gone, so the mistake shows every time.
        const QString path = editor->filePath();
        QSignalSpy reported(&manager, &je::LspManager::diagnosticsChanged);
        int touched = 0;
        connect(editor.get(), &je::CodeEditor::markersChanged, &manager, [&touched] { ++touched; });
        editor.reset();
        QVERIFY(!reported.isEmpty());
        QCOMPARE(reported.first().first().toString(), path);
        QCOMPARE(touched, 0);
    }

    void aRealServerAnswers_data() {
        QTest::addColumn<QStringList>("command");
        QTest::newRow("ty") << (qEnvironmentVariableIsSet("JEDITOR_TEST_TY") ? QStringList{qEnvironmentVariable("JEDITOR_TEST_TY"), "server"} : QStringList());
        const QString pyright = QStandardPaths::findExecutable("basedpyright-langserver");
        QTest::newRow("basedpyright") << (pyright.isEmpty() ? QStringList() : QStringList{pyright, "--stdio"});
    }

    void aRealServerAnswers() {
        QFETCH(QStringList, command);
        if (command.isEmpty()) {
            QSKIP("this language server is not installed");
        }
        Project project({});
        project.write("other.py", "def broken() -> int:\n    return \"text\"\n");
        auto settings = je::openSettings();
        settings->setValue("lsp/python", QStringLiteral("\"%1\" %2").arg(command.first(), command.last()));
        settings->sync();
        je::LspManager manager;
        manager.setProjectRoot(project.dir.path());
        manager.setChecksWholeProject(true);
        const auto off = qScopeGuard([&manager] { manager.setChecksWholeProject(false); });
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(project.write("main.py", "def area(Size):\n    return Size\n"), nullptr));
        je::EditorLsp link(&editor, &manager);
        je::SemanticColors colours(&editor, &link);
        QTRY_COMPARE_WITH_TIMEOUT(colourAt(editor, 1, 11), styleColour(je::TokenStyle::Parameter), kServerTimeoutMs);
        const QString other = project.dir.filePath("other.py");
        QTRY_VERIFY_WITH_TIMEOUT(!manager.diagnostics(other).isEmpty(), kServerTimeoutMs);
    }

private:
    // 專案資料夾與以固定答案回應的假伺服器 / A project folder and a server with canned answers.
    struct Project {
        explicit Project(QJsonObject answers) {
            const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
            usable = QFile::exists(python);
            answers.insert("capabilities",
                           QJsonObject{{"textDocumentSync", 1},
                                       {"diagnosticProvider", QJsonObject{{"identifier", "test"}, {"workspaceDiagnostics", true}}},
                                       {"semanticTokensProvider",
                                        QJsonObject{{"full", true},
                                                    {"legend", QJsonObject{{"tokenTypes", QJsonArray::fromStringList(kLegend.types)},
                                                                           {"tokenModifiers", QJsonArray::fromStringList(kLegend.modifiers)}}}}}});
            const QString file = write("answers.json", QJsonDocument(answers).toJson());
            auto settings = je::openSettings();
            settings->setValue("lsp/python", QStringLiteral("\"%1\" \"%2\" \"%3\"").arg(python, QString::fromUtf8(JEDITOR_LSP_FIXTURE), file));
            settings->sync();
        }
        QString write(const QString& name, const QByteArray& text) const {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) {
                qFatal("cannot write the test file");
            }
            return file.fileName();
        }
        QTemporaryDir dir;
        bool usable = false;
    };

    QTemporaryDir config_;
};

QTEST_MAIN(TestSemanticColors)
#include "test_semantic_colors.moc"
