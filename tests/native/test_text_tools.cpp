#include "core/Emmet.h"
#include "core/JsonFormat.h"
#include "core/PluginRegistry.h"
#include "core/SelectionRanges.h"
#include "core/SnippetCatalog.h"
#include "core/Snippets.h"
#include "core/TextEncodings.h"
#include "core/TextTransforms.h"
#include "core/TodoScan.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace je;

class TestTextTools : public QObject {
    Q_OBJECT

private slots:
    void lineTransformsKeepTheTrailingBreak() {
        QCOMPARE(text::sortLines("b\na\nC\n", false), QString("a\nb\nC\n"));
        QCOMPARE(text::reverseLines("1\n2\n3"), QString("3\n2\n1"));
        QCOMPARE(text::removeDuplicateLines("a\nb\na\n"), QString("a\nb\n"));
        QCOMPARE(text::removeBlankLines("a\n\n  \nb"), QString("a\nb"));
        QCOMPARE(text::trimTrailingWhitespace("a  \nb\t\n"), QString("a\nb\n"));
        QCOMPARE(text::joinLines("x = (\n    1,\n    2)"), QString("x = ( 1, 2)"));
        QCOMPARE(text::toggleCase("abC"), QString("ABC"));
        QCOMPARE(text::toggleCase("ABC"), QString("abc"));
    }

    void naturalSortComparesNumbersByValue() {
        QCOMPARE(text::sortLinesNaturally("file10\nfile2\nFile1\n"), QString("File1\nfile2\nfile10\n"));
        QCOMPARE(text::sortLinesNaturally("v1.10\nv1.9\nv1.2"), QString("v1.2\nv1.9\nv1.10"));
        QVERIFY(text::naturalCompare("a2", "a10") < 0);
        QVERIFY(text::naturalCompare("x007", "x7") > 0);
        QCOMPARE(text::naturalCompare("same", "same"), 0);
        // 超過 64 位元的數字照樣依數值比 / Numbers wider than 64 bits still compare by value.
        QVERIFY(text::naturalCompare("n123456789012345678901234567890", "n99") > 0);
    }

    void indentationConvertsBothWays() {
        QCOMPARE(text::indentationToSpaces("\tx\n\t  y", 4), QString("    x\n      y"));
        QCOMPARE(text::indentationToTabs("        x\n      y", 4), QString("\t\tx\n\t  y"));
    }

    void namingStylesRoundTrip() {
        QCOMPARE(text::identifierWords("parseHTTPResponse2"), (QStringList{"parse", "http", "response", "2"}));
        QCOMPARE(text::toNamingStyle("fooBarBaz", text::NamingStyle::Snake), QString("foo_bar_baz"));
        QCOMPARE(text::toNamingStyle("foo_bar", text::NamingStyle::Camel), QString("fooBar"));
        QCOMPARE(text::toNamingStyle("foo-bar", text::NamingStyle::Pascal), QString("FooBar"));
        QCOMPARE(text::toNamingStyle("FooBar", text::NamingStyle::Kebab), QString("foo-bar"));
        QCOMPARE(text::toNamingStyle("fooBar", text::NamingStyle::UpperSnake), QString("FOO_BAR"));
    }

    void encodersRoundTrip() {
        QCOMPARE(text::base64Decode(text::base64Encode("中文 ok")).value(), QString("中文 ok"));
        QVERIFY(!text::base64Decode("@@@").has_value());
        QCOMPARE(text::urlEncode("a b&c"), QString("a%20b%26c"));
        QCOMPARE(text::urlDecode("a+b%26c"), QString("a b&c"));
        QCOMPARE(text::htmlEscape("<a href=\"x\">'"), QString("&lt;a href=&quot;x&quot;&gt;&#39;"));
        QCOMPARE(text::htmlUnescape("&lt;&#65;&#x42;&amp;"), QString("<AB&"));
        QCOMPARE(text::jsonEscape("a\"b\n\x01"), QString("a\\\"b\\n\\u0001"));
        QCOMPARE(text::jsonUnescape("a\\\"b\\n\\u4e2d").value(), QString("a\"b\n中"));
        QVERIFY(!text::jsonUnescape("bad\\q").has_value());
    }

    void signedNumberConversionsRoundTrip() {
        QCOMPARE(text::convertNumberBase("-0xff", 10).value_or(""), QString("-255"));
        QCOMPARE(text::convertNumberBase("+0B110", 8).value_or(""), QString("0o6"));
        QCOMPARE(text::convertNumberBase("-0o10", 2).value_or(""), QString("-0b1000"));
        QCOMPARE(text::convertNumberBase("-0x8000000000000000", 10).value_or(""), QString("-9223372036854775808"));
        QVERIFY(!text::convertNumberBase("0x-ff", 10));
    }

    void incrementsStayWithinSignedRange() {
        QVERIFY(!text::incrementNumberAt("9223372036854775807", 0, 1));
        QVERIFY(!text::incrementNumberAt("-9223372036854775808", 0, -1));
        QCOMPARE(text::incrementNumberAt("9223372036854775806", 0, 1)->line, QString("9223372036854775807"));
        QCOMPARE(text::incrementNumberAt("-9223372036854775807", 0, -1)->line, QString("-9223372036854775808"));
    }

    void numbersConvertAndIncrement() {
        QCOMPARE(text::convertNumberBase("255", 16).value(), QString("0xff"));
        QCOMPARE(text::convertNumberBase("0xff", 2).value(), QString("0b11111111"));
        QCOMPARE(text::convertNumberBase("0b101", 10).value(), QString("5"));
        QVERIFY(!text::convertNumberBase("zz", 10).has_value());
        const auto edit = text::incrementNumberAt("x = 007 + 1", 6, 1);
        QCOMPARE(edit->line, QString("x = 008 + 1"));
        QCOMPARE(text::incrementNumberAt("n = -1", 5, 2)->line, QString("n = 1"));
        QVERIFY(!text::incrementNumberAt("none", 1, 1).has_value());
    }

    void alignmentAndStatistics() {
        QCOMPARE(text::alignByDelimiter("a = 1\nlong_name = 2\nskip", "="), QString("a         = 1\nlong_name = 2\nskip"));
        const text::TextStatistics stats = text::statistics("one two\nthree\n");
        QCOMPARE(stats.lines, 2);
        QCOMPARE(stats.words, 3);
        QCOMPARE(stats.characters, 12);
        QCOMPARE(stats.nonSpaceCharacters, 11);
    }

    void jsonKeepsKeyOrderAndComments() {
        const QString input = "{\"b\":1,\"a\":[1,2,{}],// note\n\"c\":{\"d\":\"x,y\"},\"e\":[]}";
        const QString expected = "{\n  \"b\": 1,\n  \"a\": [\n    1,\n    2,\n    {}\n  ],\n  // note\n  \"c\": {\n"
                                 "    \"d\": \"x,y\"\n  },\n  \"e\": []\n}\n";
        QCOMPARE(formatJson(input, {2}).value(), expected);
        QVERIFY(!formatJson("{\"a\": [1}", {2}).has_value());
        QVERIFY(!formatJson("{\"a\": \"x", {2}).has_value());
    }

    void jsonRejectsCorruptTokensBeforeErasingWhitespace() {
        QString error;
        QVERIFY(!formatJson("[12 34]", {4}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!formatJson("{\"x\": fals e}", {2}));
        QVERIFY(!formatJson("{\"x\": \"\\q\"}", {2}));
        QVERIFY(!formatJson("[null] 0", {4}));
    }

    void jsonHonoursLanguageAndIndentation() {
        const QString document = "{\"z\":9,// note\n\"a\":{\"n\":true},}";
        QVERIFY(!formatJson(document, {4, false, false}));
        const auto formatted = formatJson(document, {4, true, true});
        QVERIFY(formatted);
        QCOMPARE(*formatted, QString("{\n\t\"z\": 9,\n\t// note\n\t\"a\": {\n\t\t\"n\": true\n\t},\n}\n"));
        QCOMPARE(formatJson(*formatted, {4, true, true}), formatted);
        const std::atomic_bool cancel{true};
        QVERIFY(!formatJson(document, {}, nullptr, &cancel));
    }

    void jsonRejectsMismatchedClosingDelimiters() {
        QString error;
        QVERIFY(!formatJson("{\"x\":[1}}", {2}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!formatJson("}{", {2}));
    }

    void jsonLimitsIndentExpansionAndPreservesBlankLinesInComments() {
        const auto nested = QString(300, u'[') + "1" + QString(300, u']');
        QVERIFY(!formatJson(nested, {2}));
        const QString text = "{/* one\n\n  two */\"b\":0}";
        const auto result = formatJson(text, {4});
        QVERIFY(result);
        QVERIFY(result->contains("/* one\n\n  two */"));
    }

    void encodingsRoundTripAndDetect() {
        QVERIFY(isEncodingAvailable("UTF-8"));
        const QByteArray bom = encodeText("x", QLatin1StringView(kUtf8BomName)).value();
        QCOMPARE(bom, QByteArray("\xEF\xBB\xBFx"));
        QCOMPARE(detectEncoding(bom), QString(kUtf8BomName));
        QCOMPARE(decodeText(bom, QLatin1StringView(kUtf8BomName)).value(), QString("x"));
        QCOMPARE(detectEncoding("plain"), QString("UTF-8"));
        QCOMPARE(detectEncoding("\xA4\xA4\xA4\xE5"), QString("System"));
        const QByteArray utf16 = encodeText("中", "UTF-16LE").value();
        QCOMPARE(detectEncoding(utf16), QString("UTF-16LE"));
        QCOMPARE(decodeText(utf16, "UTF-16LE").value(), QString("中"));
        if (isEncodingAvailable("Big5")) {
            QCOMPARE(decodeText(encodeText("中文", "Big5").value(), "Big5").value(), QString("中文"));
        }
        QCOMPARE(lineSeparatorFromName(lineSeparatorName("\r\n")), QString("\r\n"));
    }

    void emmetParsesNumberedSiblingsAttributesAndText() {
        const QString code = R"je(  ul>li#row-$$.entry[data-i=$ aria-label='Row $']*2>a[href="/p?i=$&view=1"]{Row $}+br)je";
        const auto output = expandHtmlLine(code, "  ");
        QVERIFY2(output, qPrintable(code));
        QCOMPARE(output->text, QString("  <ul>\n"
                                       "    <li id=\"row-01\" class=\"entry\" data-i=\"1\" aria-label=\"Row 1\">\n"
                                       "      <a href=\"/p?i=1&amp;view=1\">Row 1</a>\n"
                                       "      <br>\n"
                                       "    </li>\n"
                                       "    <li id=\"row-02\" class=\"entry\" data-i=\"2\" aria-label=\"Row 2\">\n"
                                       "      <a href=\"/p?i=2&amp;view=1\">Row 2</a>\n"
                                       "      <br>\n"
                                       "    </li>\n"
                                       "  </ul>"));
        const auto input = expandHtmlLine(R"je(input[type=text disabled title="a > b + c"]+p{<test> & ok})je", "  ");
        QVERIFY(input);
        QCOMPARE(input->text, QString("<input type=\"text\" disabled title=\"a &gt; b + c\">\n<p>&lt;test&gt; &amp; ok</p>"));
    }

    void emmetGroupsAndClimbsWithoutBreakingTheCaret() {
        const auto output = expandHtmlLine("main>(h1{標題}+ul>.item$*2)+p^footer", "\t");
        QVERIFY(output);
        QCOMPARE(output->text, QString("<main>\n\t<h1>標題</h1>\n\t<ul>\n\t\t<li class=\"item1\"></li>\n"
                                       "\t\t<li class=\"item2\"></li>\n\t</ul>\n\t<p></p>\n</main>\n<footer></footer>"));
        QCOMPARE(output->caret, output->text.indexOf("</li>"));
        const auto grouped = expandHtmlLine("(dt{Key $}+dd{Value $})*2", "  ");
        QVERIFY(grouped);
        QCOMPARE(grouped->text, QString("<dt>Key 1</dt>\n<dd>Value 1</dd>\n<dt>Key 2</dt>\n<dd>Value 2</dd>"));
    }

    void emmetAllowsMixedSelectorsAndEscapedText() {
        const auto output = expandHtmlLine(R"je(task-list[data-key=x].wide>span{Price \$5})je", "\t");
        QVERIFY(output);
        QCOMPARE(output->text, QString("<task-list data-key=\"x\" class=\"wide\">\n\t<span>Price $5</span>\n</task-list>"));
        const auto empty = expandHtmlLine("input[name='']", "  ");
        QVERIFY(empty);
        QCOMPARE(empty->caret, empty->text.indexOf("\"\"") + 1);
    }

    void emmetRejectsInvalidOrExcessiveWork() {
        const QStringList invalid{"div+", "li^^p", "(p+br", "()", "p{foo", "p[text='ok]", "p[text=value",
                                  "p[id]", "p[id=x ID=y]", "p#x[id=y]", "img{plain}", "p[foo=]", "p#item+p#item",
                                  "(div+span)*51", "div*10>span*10", "(li*100)*100", "li*100000000000",
                                  "div>div>div>div>div>div>div>div>div>div>div>div>div", QString(257, 'p')};
        for (const auto& code : invalid) {
            QVERIFY2(!expandHtmlLine(code, "  "), qPrintable(code));
        }
        QVERIFY(!expandHtmlLine("section>div*90", QString(2000, ' ')));
        QVERIFY(expandHtmlLine("li*100", "  "));
    }

    void emmetStylesheetValuesKeepTheirUnitsAndRejectMalformedChains() {
        const auto result = expandCssLine("\tmt-10+z-1+lh1.5+op.5+p1e-2r-3p-4+pos:a+c#fff");
        QVERIFY(result);
        QCOMPARE(result->text, QString("\tmargin-top: -10px;\n\tz-index: -1;\n\tline-height: 1.5;\n\topacity: .5;\n"
                                       "\tpadding: 1em 2rem 3% 4px;\n\tposition: absolute;\n\tcolor: #fff;"));
        const auto empty = expandCssLine("  w+h100");
        QVERIFY(empty);
        QCOMPARE(empty->caret, empty->text.indexOf(u';'));
        for (const auto& code : QStringList{"z1.5", "op2", "m1--", "df+", "fw-1", "p:osa", "w10q", "p-4", "h1-2", "bgc#abcde",
                                            QString("m1+").repeated(16) + "p0", QString(260, ' ') + "df"}) {
            QVERIFY2(!expandCssLine(code), qPrintable(code));
        }
    }

    void boundedSnippetsDoNotGrowHugeMirrorsOrIndentation() {
        const QString mirror = QStringLiteral("${1:") + QString(1024, 'x') + u'}' + QString("$1").repeated(100);
        QVERIFY(expandSnippet(mirror, "").fields.isEmpty());
        QVERIFY(expandSnippet(QString("\n").repeated(1024), QString(128, ' ')).fields.isEmpty());
        QVERIFY(expandSnippet(QString("$1").repeated(1000), "").fields.isEmpty());
        QVERIFY(parseSnippets(R"je([{"trigger":"oops","body":["x",false]}])je").isEmpty());
        const auto large = QByteArray("[{\"trigger\":\"long\",\"body\":\"") + QByteArray(20000, 'z') + "\"}]";
        QVERIFY(parseSnippets(large).isEmpty());
    }

    void snippetCatalogRespectsFileOrderScopeLimitsAndCancellation() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto save = [&](const QString& name, const QByteArray& bytes) {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
                return QString();
            }
            return file.fileName();
        };
        const QString plugin = save("plugin.json", R"je([{"trigger":"iter","body":"plugin"},{"trigger":"abc","body":"extra"}])je");
        const QString user = save("user.json", R"je([{"trigger":"iter","body":"all"},{"trigger":"iter","body":"Python","language":"python"}])je");
        const QString large = save("large.json", QByteArray(600000, ' ') + R"je([{"trigger":"big","body":"huge"}])je");
        QVERIFY(!plugin.isEmpty() && !user.isEmpty() && !large.isEmpty());
        const QList<PluginContribution> plugins{{"test", plugin, {}, "python"}, {"big", large, {}, "python"}};
        const auto catalog = SnippetCatalog::load(plugins, user, std::atomic_bool{false});
        QVERIFY(catalog.find("python", "iter") && catalog.find("go", "iter") && catalog.find("python", "abc"));
        QCOMPARE(catalog.find("python", "iter").value().body, QString("Python"));
        QCOMPARE(catalog.find("go", "iter").value().body, QString("all"));
        QCOMPARE(catalog.find("python", "abc").value().body, QString("extra"));
        QVERIFY(!catalog.find("go", "abc"));
        QVERIFY(!catalog.find("python", "big"));
        QCOMPARE(catalog.forLanguage("go").size(), 1);
        const auto cancelled = SnippetCatalog::load(plugins, user, std::atomic_bool{true});
        QVERIFY(!cancelled.find("python", "abc"));
        QVERIFY(!cancelled.find("go", "iter"));
    }

    void surroundRespectsIndentationUnicodeAndLiteralFields() {
        const QString code = "\tif ok:\n\t\tuse('🔧$1')\n\n\tshow()\n";
        const auto value = surroundSnippet("if ${1:ready}:\r\n$INDENT$$SELECTION$\r\nelse:\r\n$INDENT$${2:pass}$END$",
                                           {code, "", "\t"});
        QVERIFY(value.valid());
        QCOMPARE(value.text, QString("\tif ready:\n\t\tif ok:\n\t\t\tuse('🔧$1')\n\n\t\tshow()\n\telse:\n\t\tpass\n"));
        QCOMPARE(value.fields.size(), 3);
        QCOMPARE(value.fields[1].ranges.first().first, value.text.indexOf("pass"));
        QCOMPARE(value.fields.last().ranges.first().first, value.text.size() - 1);
        const auto partial = surroundSnippet("try:\n$INDENT$${TM_SELECTED_TEXT}$0", {"a()\n    b()", "    ", "  "});
        QCOMPARE(partial.text, QString("try:\n      a()\n      b()"));
        QCOMPARE(snippetMode("\\$SELECTION$"), SnippetMode::Insert);
        QCOMPARE(snippetMode("\\$1$SELECTION$"), SnippetMode::Surround);
        QCOMPARE(snippetMode("${1:$SELECTION$}"), SnippetMode::Insert);
        QVERIFY(!surroundSnippet("insertion $1", {"value", "", "  "}).valid());
        QVERIFY(!surroundSnippet("$SELECTION$", {"", "", "  "}).valid());
        QVERIFY(!surroundSnippet("$SELECTION$", {QString(kMaxSnippetSelection + 1, 'a'), "", "  "}).valid());
        QVERIFY(!surroundSnippet("$SELECTION$", {QString("x\n").repeated(2048), "", "  "}).valid());
    }

    void builtInWrappersUseOnlyTheSelectedLanguage() {
        const SnippetCatalog catalog;
        QVERIFY(catalog.find("python", "if", SnippetMode::Surround));
        QVERIFY(!catalog.find("python", "if"));
        QVERIFY(!catalog.find("markdown", "if", SnippetMode::Surround));
        QVERIFY(catalog.find("markdown", "fence", SnippetMode::Surround));
        QVERIFY(catalog.find("html", "tag", SnippetMode::Surround));
        QVERIFY(catalog.find("cpp", "brackets", SnippetMode::Surround));
        for (const auto& snippet : builtInSurroundSnippets()) {
            QCOMPARE(snippetMode(snippet.body), SnippetMode::Surround);
            const auto expansion = surroundSnippet(snippet.body, {"chosen", "", "    "});
            QVERIFY2(expansion.valid(), qPrintable(snippet.trigger));
            QCOMPARE(expansion.text.count("chosen"), 1);
            QVERIFY(!expansion.text.contains("$SELECTION$"));
        }
    }

    void snippetsExpandFieldsAndMirrors() {
        const SnippetExpansion expansion = expandSnippet("for ${1:i} in ${2:xs}:\n    print($1)$0", "  ");
        QCOMPARE(expansion.text, QString("for i in xs:\n      print(i)"));
        QCOMPARE(expansion.fields.size(), 3);
        QCOMPARE(expansion.fields[0].index, 1);
        QCOMPARE(expansion.fields[0].ranges.size(), 2);
        QCOMPARE(expansion.fields[0].ranges[1].first, 25);
        QCOMPARE(expansion.fields.last().index, 0);
        QCOMPARE(expandSnippet("cost \\$5", "").text, QString("cost $5"));
        const QList<Snippet> parsed = parseSnippets(R"j([{"trigger":"hi","body":["a","b"]},{"trigger":"","body":"x"}])j", "go");
        QCOMPARE(parsed.size(), 1);
        QCOMPARE(parsed[0].body, QString("a\nb"));
        QCOMPARE(parsed[0].language, QString("go"));
        QVERIFY(!snippetsFor(builtInSnippets(), "python").isEmpty());
        QVERIFY(snippetsFor(builtInSnippets(), "rust").isEmpty());
    }

    void selectionGrowsOutwards() {
        const QString source = "f(alpha, \"be ta\")\nnext";
        TextRange range = expandSelection(source, 3, 3);
        QCOMPARE(range, (TextRange{2, 7}));
        range = expandSelection(source, range.start, range.end);
        QCOMPARE(range, (TextRange{2, 16}));
        range = expandSelection(source, range.start, range.end);
        QCOMPARE(range, (TextRange{1, 17}));
        QCOMPARE(expandSelection(source, 11, 11), (TextRange{10, 12}));
        QCOMPARE(expandSelection(source, 10, 15), (TextRange{9, 16}));
    }

    void todoWordsAreLiteralBoundedAndWholeWords() {
        const auto words = cleanTodoWords({" HACK ", "", "hack", "a.b", QString(kMaxTodoWordLength + 1, u'x')}, false);
        QCOMPARE(words, (QStringList{"HACK", "a.b"}));
        QCOMPARE(cleanTodoWords({"  ", ""}, false), defaultTodoWords());
        QStringList many;
        for (int i = 0; i < kMaxTodoWords + 5; ++i) {
            many.append(QStringLiteral("W%1").arg(i));
        }
        QCOMPARE(cleanTodoWords(many, true).size(), kMaxTodoWords);
        const auto pattern = todoPatternFor({"a.b", "@todo", "TODO2", "TODO"}, false);
        QVERIFY(pattern.isValid());
        QVERIFY(pattern.match("# A.B later").hasMatch());
        QVERIFY(!pattern.match("# axb later").hasMatch());
        QVERIFY(pattern.match("// @Todo: x").hasMatch());
        QCOMPARE(pattern.match("# todo2 x").capturedLength(), 5);
        QVERIFY(!pattern.match("# todolist").hasMatch());
        const auto exact = todoPatternFor({"FIXME"}, true);
        QVERIFY(exact.match("# FIXME").hasMatch());
        QVERIFY(!exact.match("# fixme").hasMatch());
        QVERIFY(todoPattern().match("# fixme: x").hasMatch());
    }
};

QTEST_GUILESS_MAIN(TestTextTools)
#include "test_text_tools.moc"
