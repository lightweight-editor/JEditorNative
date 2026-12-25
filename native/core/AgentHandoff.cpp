#include "core/AgentHandoff.h"

#include <QDir>

#include <algorithm>

namespace je {

namespace {

QString severityWord(DiagnosticSeverity severity) {
    switch (severity) {
    case DiagnosticSeverity::Error: return QStringLiteral("error");
    case DiagnosticSeverity::Warning: return QStringLiteral("warning");
    case DiagnosticSeverity::Information: return QStringLiteral("info");
    case DiagnosticSeverity::Hint: break;
    }
    return QStringLiteral("hint");
}

}  // namespace

QString problemsText(const ProblemsByFile& problems, const QString& root, int limit) {
    QStringList files = problems.keys();
    files.sort();
    QStringList lines;
    int count = 0;
    for (const QString& file : std::as_const(files)) {
        QList<Diagnostic> sorted = problems.value(file);
        std::stable_sort(sorted.begin(), sorted.end(), [](const Diagnostic& a, const Diagnostic& b) { return a.range.start.line < b.range.start.line; });
        for (const Diagnostic& problem : std::as_const(sorted)) {
            if (++count > limit) {
                continue;
            }
            const QString cell = problem.notebookCell < 0 ? QString() : QStringLiteral(" cell %1").arg(problem.notebookCell + 1);
            const QString origin = QStringList{problem.source, problem.code}.join(u' ').trimmed();
            lines.append(QStringLiteral("%1%2:%3:%4 %5: %6")
                             .arg(QDir(root).relativeFilePath(file), cell).arg(problem.range.start.line + 1).arg(problem.range.start.character + 1)
                             .arg(severityWord(problem.severity), problem.message.simplified())
                         + (origin.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(origin)));
        }
    }
    if (count > limit) {
        lines.append(QStringLiteral("… and %1 more").arg(count - limit));
    }
    return lines.join(u'\n');
}

}  // namespace je
