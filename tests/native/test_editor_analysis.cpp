#include "syntax/EditorAnalysis.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/SyntaxTree.h"

#include <QtTest>

#include <tree_sitter/api.h>

namespace {

je::AnalysisSnapshot python(const QString& text) {
    je::AnalysisSnapshot input;
    input.language = "python";
    input.languages = je::LanguageRegistry::instance().languages();
    input.text = text;
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, je::grammarFor(input.language));
    TSTree* tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(text.utf16()),
                                                   static_cast<uint32_t>(text.size()) * 2, TSInputEncodingUTF16LE);
    ts_parser_delete(parser);
    input.tree.reset(tree, ts_tree_delete);
    return input;
}

QStringList words(const je::AnalysisSnapshot& input) {
    QStringList result;
    for (const auto& issue : je::analyzeEditor(input).issues) {
        result.append(issue.word);
    }
    return result;
}

}  // namespace

class TestEditorAnalysis : public QObject {
    Q_OBJECT

private slots:
    void pythonProseOnly() {
        auto input = python(QStringLiteral("teh = 1  # 🌲 Teh tree\nprint('recieve')\n"
                                          "def adress():\n    \"\"\"A misspeling.\"\"\"\n    return f'Wrold {teh}'\n"));
        const auto issues = je::analyzeEditor(input).issues;
        QCOMPARE(issues.size(), 4);
        QCOMPARE(issues[0].start, input.text.indexOf("Teh"));
        QCOMPARE(issues[0].suggestions.constFirst(), "The");
        QCOMPARE(issues[1].suggestions.constFirst(), "receive");
        QCOMPARE(issues[2].suggestions.constFirst(), "misspelling");
        QCOMPARE(issues[3].suggestions.constFirst(), "World");
        input.accepted = {"teh", "recieve", "wrold"};
        QCOMPARE(words(input), QStringList{"misspeling"});
        input.spelling = false;
        QVERIFY(words(input).isEmpty());
    }

    void markdownSkipsCodeUrlsAndIdentifiers() {
        je::AnalysisSnapshot input;
        input.language = "markdown";
        input.text = "# Helo\n[adress](https://teh.com/recieve) `teh teh`\n"
                     " ````py\nteh\n```\nteh\n````\n"
                     "~~~ rst\nteh\n~~~~  \n"
                     "teh_count Email: teh@example.com https://teh.net/path myTeh\n"
                     "    teh = 2\n"
                     "**recieve**, occured.\n~~~\nteh\n";
        QCOMPARE(words(input), QStringList({"Helo", "adress", "recieve", "occured"}));
    }

    void pluginStringAndCommentRules() {
        je::AnalysisSnapshot input;
        input.language = "json";
        input.text = "{\"teh\": \"recieve\", \"label\": \"my_teh\"}";
        input.rules = je::HighlightRules::forLanguage(input.language);
        QVERIFY(input.rules);
        QCOMPARE(words(input), QStringList{"recieve"});
        input.language = "cpp";
        input.text = "int teh; /* teh\nrecieve */\nconst char* label = \"mispelled\";\n";
        input.rules = je::HighlightRules::forLanguage(input.language);
        QVERIFY(input.rules);
        QCOMPARE(words(input), QStringList({"teh", "recieve", "mispelled"}));
    }

    void injectPythonLiteralsWithoutTouchingFStrings() {
        auto input = python(QStringLiteral(
            "query = 'select teh from logs'\n"
            "payload = json.loads(\"{\\\"key\\\":true}\")\n"
            "pattern = re.compile(r\"\\d+\")\n"
            "# language=SQL\n"
            "data = \"\"\"some sql extension\"\"\"\n"
            "title = \"teh\"\n"
            "name = f'select {teh}'\n"
            "blob = b\"select blob\"\n"));
        const auto result = je::analyzeEditor(input);
        QCOMPARE(result.fragments.size(), 5);
        QCOMPARE(result.fragments[0].language, "sql");
        QCOMPARE(result.fragments[0].text, "select teh from logs");
        QCOMPARE(result.fragments[1].language, "json");
        QCOMPARE(result.fragments[1].text, "{\"key\":true}");
        QCOMPARE(result.fragments[2].language, "regex");
        QCOMPARE(result.fragments[2].text, "\\d+");
        QCOMPARE(result.fragments[2].host, je::EmbeddedCode::Host::RawPython);
        QCOMPARE(result.fragments[3].language, "sql");
        QVERIFY(result.fragments[4].language.isEmpty());
        QCOMPARE(result.issues.size(), 1);
        QCOMPARE(result.issues[0].start, input.text.indexOf("\"teh\"") + 1);
        QStringList tokens;
        for (const auto& token : result.tokens) {
            tokens.append(input.text.mid(token.start, token.end - token.start));
        }
        QVERIFY(tokens.contains("select"));
        QVERIFY(tokens.contains("\\\"key\\\""));
        QVERIFY(tokens.contains("\\d"));
        input.injections = false;
        QVERIFY(je::analyzeEditor(input).fragments.isEmpty());
    }

    void injectionDoesNotMistakeOrdinaryProseForSql() {
        auto input = python(QStringLiteral("text = 'Select your file'\n"
                                         "regular = re.search(r'^[a-z]+$', 'recieve')\n"
                                         "data = '{\"a\": 1}'\n"
                                         "db.execute('pragma user_version')\n"));
        const auto result = je::analyzeEditor(input);
        QCOMPARE(result.fragments.size(), 5);
        QVERIFY(result.fragments[0].language.isEmpty());
        QCOMPARE(result.fragments[1].language, "regex");
        QVERIFY(result.fragments[2].language.isEmpty());
        QCOMPARE(result.fragments[3].language, "json");
        QCOMPARE(result.fragments[4].language, "sql");
        QCOMPARE(words(input), QStringList{"recieve"});
    }

    void markdownFencesResolveLanguageAliasesAndClosingRuns() {
        je::AnalysisSnapshot input;
        input.language = "markdown";
        input.spelling = false;
        input.languages = je::LanguageRegistry::instance().languages();
        input.text = "  ````py title\nprint('x')\n```\n  ````\n"
                     "~~~js\nconst a = 1;\n~~~~\n"
                     "```json\n{\"x\": true}\n```\n"
                     "~~~sql\nunclosed";
        const auto result = je::analyzeEditor(input);
        QCOMPARE(result.fragments.size(), 3);
        QCOMPARE(result.fragments[0].language, "python");
        QCOMPARE(result.fragments[0].text, "print('x')\n```\n");
        QCOMPARE(result.fragments[1].language, "javascript");
        QCOMPARE(result.fragments[1].text, "const a = 1;\n");
        QCOMPARE(result.fragments[2].language, "json");
        QVERIFY(!result.tokens.isEmpty());
        QCOMPARE(input.text.mid(result.tokens.first().start, 5), "print");
        for (const auto& code : result.fragments) {
            QCOMPARE(input.text.mid(code.start, code.end - code.start), code.text);
        }
    }

    void definitionLinksTargetNamesAboveDecorators() {
        auto input = python("class Service:\n    @staticmethod\n    async def load():\n        def inner(): pass\n");
        input.injections = input.spelling = false;
        QVERIFY(je::analyzeEditor(input).definitions.isEmpty());
        input.codeVision = true;
        const auto result = je::analyzeEditor(input);
        QCOMPARE(result.definitions.size(), 3);
        QCOMPARE(result.definitions[0].line, 0);
        QCOMPARE(result.definitions[0].position, input.text.indexOf("Service"));
        QCOMPARE(result.definitions[1].line, 1);
        QCOMPARE(result.definitions[1].column, 4);
        QCOMPARE(result.definitions[1].position, input.text.indexOf("load"));
        QCOMPARE(result.definitions[2].line, 3);
        QCOMPARE(result.definitions[2].position, input.text.indexOf("inner"));
    }

    void enforcesLimitsAndCancellation() {
        je::AnalysisSnapshot input;
        input.language = "markdown";
        input.text = QString("teh ").repeated(2000);
        QCOMPARE(words(input).size(), je::EditorAnalysis::kMaxIssues);
        std::stop_source cancel;
        cancel.request_stop();
        QVERIFY(je::analyzeEditor(input, cancel.get_token()).issues.isEmpty());
        input.text = QString("teh ").repeated(je::AnalysisSnapshot::kMaxChars);
        QVERIFY(words(input).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestEditorAnalysis)
#include "test_editor_analysis.moc"
