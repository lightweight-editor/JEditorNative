// 交給代理的問題清單 / The list of problems for an agent.

#include "core/AgentHandoff.h"
#include "core/PytestResults.h"
#include "core/ReviewComments.h"

#include <QtTest>

class TestAgentHandoff : public QObject {
    Q_OBJECT

private slots:
    void separateReceiptsForTheSameTerminalAndTree() {
        je::HandoffHistory history;
        QVERIFY(!history.current());
        je::HandoffReceipt receipt;
        receipt.terminal = "terminal";
        receipt.point = je::Checkpoint{.tree = "same"};
        receipt.comments = {3, 6};
        QCOMPARE(history.record(receipt), 0);
        receipt.comments = {6};
        receipt.source = 1;
        QCOMPARE(history.record(receipt), 0);
        QCOMPARE(history.current()->number, 2);
        QCOMPARE(history.current()->source, 1);
        QVERIFY(history.select(1));
        QCOMPARE(history.current()->comments, QList<int>({3, 6}));
        for (int i = 3; i <= 5; ++i) {
            QCOMPARE(history.record(receipt), 0);
        }
        QVERIFY(history.select(1));
        QCOMPARE(history.record(receipt), 1);
        QVERIFY(!history.select(1));
        QCOMPARE(history.current()->number, 6);
        QCOMPARE(history.recent().size(), 5);
        QVERIFY(history.select(2));
        QVERIFY(!history.find(history.current()->source));
    }

    void returnDraftKeepsOnlyOpenCommentsAndFailedCases() {
        je::HandoffDraft draft;
        draft.purpose = je::HandoffPurpose::Return;
        draft.source = 4;
        draft.addComment({.id = 1, .handled = true});
        draft.addComment({.id = 2, .path = "limits.py", .text = "Still broken", .source = "PR"});
        je::TestCaseResult test;
        test.nodeId = "limits.py::test_edge[1]";
        test.outcome = je::TestCaseResult::Outcome::Skipped;
        draft.addRetestFailure(test);
        test.outcome = je::TestCaseResult::Outcome::Failed;
        test.nodeId = "limits.py::test_edge[2]";
        draft.addRetestFailure(test);
        draft.addRetestFailure(test);
        QVERIFY(!draft.addFailure(9, test));
        QCOMPARE(draft.commentIds(), QList<int>{2});
        QCOMPARE(draft.testIds(), QStringList{test.nodeId});
        QVERIFY(draft.preview().contains(je::othersWroteThis()));
        QVERIFY(!draft.preview().contains("[1]"));
        draft.clear();
        QCOMPARE(draft.source, 0);
        QCOMPARE(draft.purpose, je::HandoffPurpose::Work);
    }

    void selectedItemsDriveBothPreviewAndRetest() {
        je::HandoffDraft draft;
        draft.goal = "Keep the API";
        je::TestCaseResult test;
        test.outcome = je::TestCaseResult::Outcome::Failed;
        test.nodeId = "a.py::test_sum[零]";
        test.details = "unnecessary trace";
        draft.addFailure(17, test);
        draft.addFailure(17, test);
        test.nodeId = "b.py::test_sum[零]";
        draft.addFailure(17, test);
        draft.items[0].body = "Expected 0";
        draft.items[1].included = false;
        je::ReviewComment comment{.id = 2, .path = "a.py", .line = 5, .text = "Check overflow", .source = "pr"};
        draft.addComment(comment);
        draft.addComment(comment);
        QCOMPARE(draft.items.size(), 3);
        const auto preview = draft.preview();
        QVERIFY(preview.startsWith("Keep the API"));
        QVERIFY(preview.contains("a.py::test_sum[零]"));
        QVERIFY(preview.contains("Expected 0"));
        QVERIFY(!preview.contains("unnecessary trace"));
        QVERIFY(!preview.contains("b.py"));
        QVERIFY(preview.contains(je::othersWroteThis()));
        QVERIFY(preview.contains("Check overflow"));
        QCOMPARE(draft.testIds(), QStringList{"a.py::test_sum[零]"});
        QCOMPARE(draft.commentIds(), QList<int>{2});
        draft.items.last().included = false;
        QVERIFY(!draft.preview().contains(je::othersWroteThis()));
        draft.clear();
        QVERIFY(draft.preview().isEmpty());
        QVERIFY(draft.items.isEmpty());
        QCOMPARE(draft.session, 0);
    }

    void differentRunsCannotShareRerunTargets() {
        je::HandoffDraft draft;
        je::TestCaseResult test;
        test.outcome = je::TestCaseResult::Outcome::Error;
        test.nodeId = "a.py::test_a";
        QVERIFY(draft.addFailure(2, test));
        QVERIFY(!draft.addFailure(3, test));
        QCOMPARE(draft.session, 2);
        draft.goal = QString(40, u'中');
        QVERIFY(!draft.exceedsLimit(100).isEmpty());
        QVERIFY(draft.exceedsLimit(4096).isEmpty());
    }

    void previewUsesTerminalTextAndCountsThePasteMarkers() {
        je::HandoffDraft draft;
        draft.goal = QStringLiteral("one\r\ntwo\x1b[201~");
        QCOMPARE(draft.preview(), QStringLiteral("one\ntwo"));
        QVERIFY(draft.exceedsLimit(19).isEmpty());
        draft.addComment({.id = 7, .path = "sum.py", .line = 2, .text = "零"});
        QCOMPARE(draft.exceedsLimit(19), QStringLiteral("#7 sum.py:2"));
    }

    void problemsAreSortedAndLimited() {
        const auto problem = [](int line, je::DiagnosticSeverity severity, const QString& message, const QString& code = {}) {
            je::Diagnostic diagnostic;
            diagnostic.range.start = {line, 4};
            diagnostic.severity = severity;
            diagnostic.message = message;
            diagnostic.source = "ty";
            diagnostic.code = code;
            return diagnostic;
        };
#ifdef Q_OS_WIN
        const QString root = "C:/p";
#else
        const QString root = "/p";
#endif
        je::ProblemsByFile problems;
        problems.insert(root + "/src/b.py", {problem(0, je::DiagnosticSeverity::Hint, "Unused")});
        problems.insert(root + "/src/a.py", {problem(9, je::DiagnosticSeverity::Warning, "Two\n  lines"), problem(2, je::DiagnosticSeverity::Error, "No such name", "unresolved-reference")});
        const QString all = "src/a.py:3:5 error: No such name [ty unresolved-reference]\n"
                            "src/a.py:10:5 warning: Two lines [ty]\n"
                            "src/b.py:1:5 hint: Unused [ty]";
        QCOMPARE(je::problemsText(problems, root, 10), all);
        QCOMPARE(je::problemsText(problems, root, 1), QString("src/a.py:3:5 error: No such name [ty unresolved-reference]\n… and 2 more"));
        QCOMPARE(je::problemsText({}, root, 10), QString());
    }
};

QTEST_GUILESS_MAIN(TestAgentHandoff)
#include "test_agent_handoff.moc"
