#include "syntax/EditorAnalysis.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/SyntaxTree.h"

#include <QtTest>

#include <tree_sitter/api.h>

namespace {

je::AnalysisSnapshot python(const QString& text) {
    je::AnalysisSnapshot input;
    input.language = "python";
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
