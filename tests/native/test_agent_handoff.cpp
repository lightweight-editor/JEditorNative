// 交給代理的問題清單 / The list of problems for an agent.

#include "core/AgentHandoff.h"

#include <QtTest>

class TestAgentHandoff : public QObject {
    Q_OBJECT

private slots:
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
        je::ProblemsByFile problems;
        problems.insert("C:/p/src/b.py", {problem(0, je::DiagnosticSeverity::Hint, "Unused")});
        problems.insert("C:/p/src/a.py", {problem(9, je::DiagnosticSeverity::Warning, "Two\n  lines"), problem(2, je::DiagnosticSeverity::Error, "No such name", "unresolved-reference")});
        const QString all = "src/a.py:3:5 error: No such name [ty unresolved-reference]\n"
                            "src/a.py:10:5 warning: Two lines [ty]\n"
                            "src/b.py:1:5 hint: Unused [ty]";
        QCOMPARE(je::problemsText(problems, "C:/p", 10), all);
        QCOMPARE(je::problemsText(problems, "C:/p", 1), QString("src/a.py:3:5 error: No such name [ty unresolved-reference]\n… and 2 more"));
        QCOMPARE(je::problemsText({}, "C:/p", 10), QString());
    }
};

QTEST_GUILESS_MAIN(TestAgentHandoff)
#include "test_agent_handoff.moc"
