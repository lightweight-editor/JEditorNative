#include "core/EditorNavigation.h"
#include "core/RecentLocations.h"
#include "core/ReplaceInFiles.h"

#include <QtTest>

namespace {

je::Diagnostic diagnostic(int line, je::DiagnosticSeverity severity) {
    je::Diagnostic result;
    result.range = {{line, 0}, {line, 1}};
    result.severity = severity;
    return result;
}

}  // namespace

class TestEditorNavigation : public QObject {
    Q_OBJECT

private slots:
    void testFilesMapBothWays() {
        QVERIFY(je::isTestFile("C:/p/tests/test_app.py"));
        QVERIFY(je::isTestFile("C:/p/app_test.py"));
        QVERIFY(!je::isTestFile("C:/p/app.py"));
        const QStringList tests = je::testFileCandidates("C:/p", "C:/p/src/pkg/app.py");
        QCOMPARE(tests.first(), QString("C:/p/src/pkg/test_app.py"));
        QVERIFY(tests.contains("C:/p/tests/test_app.py"));
        QVERIFY(tests.contains("C:/p/tests/pkg/test_app.py"));
        const QStringList subjects = je::subjectFileCandidates("C:/p", "C:/p/tests/pkg/test_app.py");
        QVERIFY(subjects.contains("C:/p/pkg/app.py"));
        QVERIFY(subjects.contains("C:/p/src/pkg/app.py"));
    }

    void bracketsMatchAndEnclose() {
        const QString text = "f(a, [b, c])";
        QCOMPARE(je::matchingBracketPosition(text, 1), 11);
        QCOMPARE(je::matchingBracketPosition(text, 12), 1);
        QCOMPARE(je::matchingBracketPosition(text, 3), -1);
        const auto pair = je::enclosingBracketPair(text, 7);
        QVERIFY(pair.has_value());
        QCOMPARE(pair->first, 5);
        QCOMPARE(pair->second, 10);
        QVERIFY(!je::enclosingBracketPair("x = 1", 2).has_value());
    }

    void indentedBlocksSpanTheirLines() {
        const QStringList lines = {"def f():", "    a = 1", "", "    b = 2", "x = 3"};
        const auto block = je::indentedBlockLines(lines, 1);
        QCOMPARE(block.first, 1);
        QCOMPARE(block.second, 3);
    }

    void wordsExpandNearestFirst() {
        const QString text = "value valley other\nva";
        QCOMPARE(je::wordExpansions(text, static_cast<int>(text.size())), (QStringList{"valley", "value"}));
        QVERIFY(je::wordExpansions(text, 0).isEmpty());
    }

    void diagnosticsStepErrorsFirstAndWrap() {
        const QList<je::Diagnostic> list = {diagnostic(2, je::DiagnosticSeverity::Warning),
                                            diagnostic(5, je::DiagnosticSeverity::Error),
                                            diagnostic(9, je::DiagnosticSeverity::Error)};
        QCOMPARE(je::nextDiagnostic(list, {5, 0}, true)->range.start.line, 9);
        QCOMPARE(je::nextDiagnostic(list, {9, 0}, true)->range.start.line, 5);
        QCOMPARE(je::nextDiagnostic(list, {6, 0}, false)->range.start.line, 5);
        const QList<je::Diagnostic> warnings = {diagnostic(2, je::DiagnosticSeverity::Warning)};
        QCOMPARE(je::nextDiagnostic(warnings, {0, 0}, true)->range.start.line, 2);
        QVERIFY(!je::nextDiagnostic({}, {0, 0}, true).has_value());
    }

    void adjacentLinesAndPaths() {
        QCOMPARE(*je::adjacentLine({10, 2, 20}, 10, 1), 20);
        QCOMPARE(*je::adjacentLine({10, 2, 20}, 10, -1), 2);
        QVERIFY(!je::adjacentLine({10}, 10, 1).has_value());
        // 絕對路徑在 Windows 有磁碟機代號，在 Linux 只從 / 開始
        // Absolute paths carry a drive letter on Windows and start at / elsewhere.
#ifdef Q_OS_WIN
        const QString drive = QStringLiteral("C:");
#else
        const QString drive;
#endif
        const auto components = je::pathComponents(drive + "/p/src/app.py");
        QCOMPARE(components.first().first, QString("app.py"));
        QCOMPARE(components.at(1).second, drive + "/p/src");
        QVERIFY(components.size() >= 3);
    }

    void tabJumpsOnlyOverClosingCharacters() {
        QVERIFY(je::canJumpOutOfClosing("\")"));
        QVERIFY(!je::canJumpOutOfClosing(") + 1"));
        QVERIFY(!je::canJumpOutOfClosing(""));
    }

    void autoIndentFollowsBlocks() {
        const QStringList braces = {"if (x) {", "y();", "}"};
        QCOMPARE(je::autoIndentLines(braces, 1, 2, 4, false), (QStringList{"    y();", "}"}));
        const QStringList python = {"def f():", "x = 1", "  y = 2", "        z = 3"};
        QCOMPARE(je::autoIndentLines(python, 1, 3, 4, true), (QStringList{"    x = 1", "    y = 2", "    z = 3"}));
    }

    void recentLocationsMergeAndWalkEdits() {
        je::RecentLocations recent;
        recent.record({"C:/p/a.py", 10, 0}, true);
        recent.record({"C:/p/b.py", 3, 0}, false);
        recent.record({"C:/p/a.py", 12, 0}, false);
        QCOMPARE(recent.locations().size(), 2);
        QVERIFY(recent.locations().first().edited);
        recent.record({"C:/p/c.py", 40, 0}, true);
        QCOMPARE(recent.previousEdit({"C:/p/x.py", 0, 0})->path, QString("C:/p/c.py"));
        QCOMPARE(recent.previousEdit({"C:/p/c.py", 40, 0})->path, QString("C:/p/a.py"));
        recent.renamePath("C:/p/a.py", QString());
        QCOMPARE(recent.locations().size(), 2);
    }

    void fileMasksAndScopesFilterTheFiles() {
        QVERIFY(je::matchesFileMask("src/app.py", "*.py, *.md"));
        QVERIFY(!je::matchesFileMask("src/app.js", "*.py; *.md"));
        QVERIFY(!je::matchesFileMask("tests/test_app.py", "*.py, !test_*"));
        QVERIFY(je::matchesFileMask("anything.txt", ""));
        const QStringList files = {"src/app.py", "src/util.js", "docs/a.md", "srcx/b.py"};
        QCOMPARE(je::filterSearchFiles(files, "src", "*.py"), QStringList{"src/app.py"});
        QCOMPARE(je::filterSearchFiles(files, "", "*.md"), QStringList{"docs/a.md"});
    }

    void replacementIsLiteralUnlessRegex() {
        int count = 0;
        const QRegularExpression literal(QRegularExpression::escape("a.b"));
        QCOMPARE(je::replaceMatches("a.b axb a.b", literal, "\\1", false, &count), QString("\\1 axb \\1"));
        QCOMPARE(count, 2);
        const QRegularExpression groups("(\\w+)=(\\w+)");
        QCOMPARE(je::replaceMatches("x=1, y=2", groups, "\\2=\\1", true, &count), QString("1=x, 2=y"));
        QCOMPARE(count, 2);
    }
};

QTEST_GUILESS_MAIN(TestEditorNavigation)
#include "test_editor_navigation.moc"
