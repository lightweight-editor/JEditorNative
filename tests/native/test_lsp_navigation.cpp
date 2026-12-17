#include "core/LspNavigation.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>

namespace {

// JSON 以單引號寫，用到時換成雙引號：moc 讀不懂自訂分隔符的原始字串
// The JSON is written with single quotes and swapped at use: moc cannot read raw strings with a
// custom delimiter.
QByteArray json(const char* text) {
    return QByteArray(text).replace('\'', '"');
}

QJsonValue parse(const char* text) {
    return QJsonDocument::fromJson(json(text)).array();
}

const char kSymbols[] =
    "[{'name': 'Shape', 'kind': 5, 'containerName': 'geometry',"
    " 'location': {'uri': 'file:///C:/p/geometry.py', 'range': {'start': {'line': 3, 'character': 6},"
    " 'end': {'line': 3, 'character': 11}}}},"
    " {'name': 'area', 'kind': 6, 'location': {'uri': 'file:///C:/p/geometry.py'}},"
    " {'name': '', 'kind': 5, 'location': {'uri': 'file:///C:/p/x.py'}}]";

const char kItem[] =
    "{'name': 'run', 'detail': 'app', 'uri': 'file:///C:/p/app.py',"
    " 'range': {'start': {'line': 9, 'character': 0}, 'end': {'line': 12, 'character': 0}},"
    " 'selectionRange': {'start': {'line': 9, 'character': 4}, 'end': {'line': 9, 'character': 7}}}";

}  // namespace

class TestLspNavigation : public QObject {
    Q_OBJECT

private slots:
    void workspaceSymbolsInBothShapes() {
        const auto symbols = je::parseWorkspaceSymbols(parse(kSymbols));
        QCOMPARE(symbols.size(), 2);
        QCOMPARE(symbols[0].container, QString("geometry"));
        QCOMPARE(symbols[0].position.line, 3);
        QVERIFY(symbols[0].path.endsWith("geometry.py"));
        QCOMPARE(symbols[1].position.line, 0);
        QVERIFY(je::isClassLikeKind(symbols[0].kind));
        QVERIFY(!je::isClassLikeKind(symbols[1].kind));
    }

    void hierarchyItemsAndCalls() {
        const char* item = kItem;
        const QJsonValue items = QJsonDocument::fromJson("[" + json(item) + "]").array();
        const auto parsed = je::parseHierarchyItems(items);
        QCOMPARE(parsed.size(), 1);
        QCOMPARE(parsed[0].position, (je::LspPosition{9, 4}));
        QCOMPARE(parsed[0].raw.value("name").toString(), QString("run"));
        const QJsonValue calls = QJsonDocument::fromJson("[{\"from\": " + json(item) + ", \"fromRanges\": []}]").array();
        QCOMPARE(je::parseHierarchyCalls(calls, true).first().name, QString("run"));
        QVERIFY(je::parseHierarchyCalls(calls, false).first().name.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLspNavigation)
#include "test_lsp_navigation.moc"
