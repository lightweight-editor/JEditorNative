#include "core/ExtraLanguageServers.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QJsonDocument>
#include <QtTest>

namespace {

QJsonValue json(const char* text) {
    const QJsonDocument document = QJsonDocument::fromJson(text);
    return document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
}

QString sample(const QString& name) {
    return QDir::cleanPath(QDir::temp().filePath(name));
}

}  // namespace

class TestLspTypes : public QObject {
    Q_OBJECT

private slots:
    void aPathSurvivesTheTripThroughAUri() {
        const QString path = sample("some folder/中文.py");
        const QString uri = je::pathToUri(path);
        QVERIFY(uri.startsWith("file:///"));
        QVERIFY(!uri.contains(u' '));
        QCOMPARE(je::pathKey(je::uriToPath(uri)), je::pathKey(path));
    }

    void macSystemLinksShareAKeyWithTheirTargets() {
        // 只有 /var、/tmp、/etc 本身與其下的路徑會折回；名稱相近的資料夾不受影響
        // Only /var, /tmp and /etc themselves and paths below them fold; look-alike folders are untouched.
        QCOMPARE(je::withoutSystemAlias("/private/variable/x"), QString("/private/variable/x"));
        QCOMPARE(je::withoutSystemAlias("/home/private/var/x"), QString("/home/private/var/x"));
        QVERIFY(!je::isSystemLink("/var/folders"));
        QVERIFY(!je::isSystemLink("/usr"));
#ifdef Q_OS_MACOS
        QCOMPARE(je::withoutSystemAlias("/private/var/folders/x"), QString("/var/folders/x"));
        QCOMPARE(je::withoutSystemAlias("/private/tmp"), QString("/tmp"));
        QCOMPARE(je::pathKey("/private/var/folders/x/../y"), je::pathKey("/var/folders/y"));
        QVERIFY(je::isSystemLink("/var"));
        QVERIFY(je::isSystemLink("/tmp/"));
#else
        QCOMPARE(je::withoutSystemAlias("/private/var/folders/x"), QString("/private/var/folders/x"));
        QVERIFY(!je::isSystemLink("/var"));
#endif
    }

    void diagnosticsKeepTheirSeverityAndCode() {
        const QList<je::Diagnostic> parsed = je::parseDiagnostics(json(R"([
            {"range": {"start": {"line": 2, "character": 4}, "end": {"line": 2, "character": 9}},
             "severity": 2, "message": "unused", "source": "ruff", "code": "F401"},
            {"range": {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 1}},
             "message": "no severity", "code": 7}
        ])").toArray());
        QCOMPARE(parsed.size(), 2);
        QCOMPARE(parsed[0].severity, je::DiagnosticSeverity::Warning);
        QCOMPARE(parsed[0].code, QString("F401"));
        QCOMPARE(parsed[0].range.start.character, 4);
        QCOMPARE(parsed[1].severity, je::DiagnosticSeverity::Error);
        QCOMPARE(parsed[1].code, QString("7"));
    }

    void locationsComeFromALocationAListOrLocationLinks() {
        const QString uri = je::pathToUri(sample("a.py"));
        const QString single = QStringLiteral(R"({"uri": "%1", "range": {"start": {"line": 1, "character": 2}, "end": {"line": 1, "character": 3}}})").arg(uri);
        QCOMPARE(je::parseLocations(json(single.toUtf8().constData())).size(), 1);
        // 多行的原始字串不能放進巨集參數（MSVC），所以這裡不用 QStringLiteral
        // A multi-line raw string cannot be a macro argument under MSVC, hence no QStringLiteral here.
        const QString links = QString::fromUtf8(R"([{"targetUri": "%1",
            "targetRange": {"start": {"line": 5, "character": 0}, "end": {"line": 9, "character": 0}},
            "targetSelectionRange": {"start": {"line": 5, "character": 4}, "end": {"line": 5, "character": 8}}}])").arg(uri);
        const QList<je::LspLocation> parsed = je::parseLocations(json(links.toUtf8().constData()));
        QCOMPARE(parsed.size(), 1);
        QCOMPARE(parsed[0].range.start, (je::LspPosition{5, 4}));
        QVERIFY(je::parseLocations(QJsonValue()).isEmpty());
    }

    void hoverAcceptsMarkupStringsAndArrays() {
        QCOMPARE(je::parseHoverText(json(R"j({"contents": {"kind": "markdown", "value": "def f()"}})j")), QString("def f()"));
        QCOMPARE(je::parseHoverText(json(R"({"contents": ["a", {"language": "python", "value": "b"}]})")), QString("a\n\nb"));
        QVERIFY(je::parseHoverText(QJsonValue()).isEmpty());
    }

    void completionsAreSortedAndKeepTheirEdits() {
        const QList<je::CompletionEntry> entries = je::parseCompletions(json(R"j({"isIncomplete": false, "items": [
            {"label": "zeta", "sortText": "b"},
            {"label": "alpha", "sortText": "a", "textEdit": {"range": {"start": {"line": 0, "character": 0},
             "end": {"line": 0, "character": 2}}, "newText": "alpha()"}}
        ]})j"));
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries[0].label, QString("alpha"));
        QVERIFY(entries[0].hasEdit);
        QCOMPARE(entries[0].edit.newText, QString("alpha()"));
        QCOMPARE(entries[1].insertText, QString("zeta"));
    }

    void completionLimitKeepsLateAndStableRanks() {
        QJsonArray items;
        for (int i = 0; i < 350; ++i) {
            items.append(QJsonObject{{"label", QString("candidate%1").arg(i)}, {"sortText", "b"}});
        }
        items.append(QJsonObject{{"label", "winner"}, {"sortText", "a"}});
        const auto entries = je::parseCompletions(items);
        QCOMPARE(entries.size(), 300);
        QCOMPARE(entries.first().label, QString("winner"));
        QCOMPARE(entries[1].label, QString("candidate0"));
        QCOMPARE(entries.last().label, QString("candidate298"));
    }

    void completionFiltersByAliasBeforeRankingAndHonoursCancellation() {
        QJsonArray items;
        for (int i = 0; i < 500; ++i) {
            items.append(QJsonObject{{"label", QString("alpha%1").arg(i)}});
        }
        items.append(QJsonObject{{"label", "zulu"}, {"filterText", "searchMe"}});
        const auto entries = je::parseCompletions(items, u"CHme");
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().label, QString("zulu"));
        QCOMPARE(entries.first().sourceIndex, 500);
        const std::atomic_bool cancel(true);
        QVERIFY(je::parseCompletions(items, u"CHme", &cancel).isEmpty());
    }

    void completionKeepsTheImportAndWhereTheNameComesFrom() {
        const QJsonArray items = json(R"j([
            {"label": "OrderedDict", "sortText": "0", "labelDetails": {"detail": " (import collections)"},
             "additionalTextEdits": [{"range": {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 0}},
                                      "newText": "from collections import OrderedDict\n"}]},
            {"label": "OrderedDict", "sortText": "1", "labelDetails": {"description": "typing"}, "data": {"id": 7}},
            {"label": "broken", "additionalTextEdits": [{"newText": "import x"}]}
        ])j").toArray();
        const auto entries = je::parseCompletions(items);
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries[0].origin, QString("(import collections)"));
        QCOMPARE(entries[0].additionalEdits.size(), 1);
        QCOMPARE(entries[0].additionalEdits.first().newText, QString("from collections import OrderedDict\n"));
        QVERIFY(entries[0].unresolved.isEmpty());
        QCOMPARE(entries[1].origin, QString("typing"));
        QCOMPARE(entries[1].unresolved, items.at(1).toObject());
        QCOMPARE(je::mergeCompletions({entries, entries}).size(), 2);
        QJsonArray many;
        for (int i = 0; i < 65; ++i) {
            many.append(items.at(0).toObject().value("additionalTextEdits").toArray().first());
        }
        QVERIFY(!je::parseAdditionalEdits(QJsonObject{{"additionalTextEdits", many}}));
    }

    void completionRejectsInvalidOrOversizedEdits() {
        const auto edit = json(R"j({"insert":{"start":{"line":1,"character":0},"end":{"line":1,"character":2}},
                                     "newText":"print"})j").toObject();
        const QJsonArray items{QJsonObject{},
                               QJsonObject{{"label", "missing range"}, {"textEdit", QJsonObject{{"newText", "oops"}}}},
                               QJsonObject{{"label", "long"}, {"insertText", QString(64 * 1024, u'x')}},
                               QJsonObject{{"label", "print"}, {"textEdit", edit}}};
        const auto entries = je::parseCompletions(items);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().label, QString("print"));
        QCOMPARE(entries.first().edit.range.end, (je::LspPosition{1, 2}));
    }

    void aWorkspaceEditGroupsEditsByFile() {
        const QString uri = je::pathToUri(sample("m.py"));
        const QString text = QString::fromUtf8(R"({"documentChanges": [{"textDocument": {"uri": "%1", "version": 1}, "edits": [
            {"range": {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 1}}, "newText": "y"}]},
            {"kind": "create", "uri": "%1"}]})").arg(uri);
        const QHash<QString, QList<je::LspTextEdit>> edits = je::parseWorkspaceEdit(json(text.toUtf8().constData()));
        QCOMPARE(edits.size(), 1);
        QCOMPARE(edits.cbegin().value().size(), 1);
        QCOMPARE(edits.cbegin().value().first().version, 1);
        QVERIFY(je::checkedWorkspaceEdit(json(text.toUtf8().constData())).isEmpty());
    }

    void editsApplyBackToFrontAndClampToTheLine() {
        const QString text = "x = 1\nprint(x)\n";
        const QList<je::LspTextEdit> edits = {
            {{{0, 0}, {0, 1}}, "value"},
            {{{1, 6}, {1, 7}}, "value"},
            {{{1, 100}, {1, 200}}, "  # end"},
        };
        QCOMPARE(je::applyTextEdits(text, edits), QString("value = 1\nprint(value)  # end\n"));
    }

    void hierarchicalSymbolsAreFlattenedWithTheirDepth() {
        const QList<je::SymbolEntry> symbols = je::parseDocumentSymbols(json(R"([
            {"name": "Widget", "kind": 5,
             "range": {"start": {"line": 0, "character": 0}, "end": {"line": 9, "character": 0}},
             "selectionRange": {"start": {"line": 0, "character": 6}, "end": {"line": 0, "character": 12}},
             "children": [{"name": "draw", "kind": 6,
                "range": {"start": {"line": 3, "character": 4}, "end": {"line": 5, "character": 0}},
                "selectionRange": {"start": {"line": 3, "character": 8}, "end": {"line": 3, "character": 12}}}]}
        ])"));
        QCOMPARE(symbols.size(), 2);
        QCOMPARE(symbols[1].name, QString("draw"));
        QCOMPARE(symbols[1].depth, 1);
        QCOMPARE(je::symbolKindName(symbols[0].kind), QString("class"));
    }
};

QTEST_APPLESS_MAIN(TestLspTypes)
#include "test_lsp_types.moc"
