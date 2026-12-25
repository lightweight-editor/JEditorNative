#include "core/ReviewHints.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <optional>

namespace je {

namespace {

constexpr int kMaxLostTests = 50;
constexpr qsizetype kMaxCodeChars = 100;

QString tr(const char* text) {
    return QCoreApplication::translate("Review", text);
}

QRegularExpression pattern(const char* text) {
    return QRegularExpression(QString::fromLatin1(text), QRegularExpression::CaseInsensitiveOption);
}

/// 自動執行的設定，依路徑認出 / Settings that run by themselves, known by their path.
QString automationReason(const QString& path) {
    static const QRegularExpression ci = pattern(R"(^\.github/(workflows|actions)/|(^|/)\.gitlab-ci\.yml$|(^|/)Jenkinsfile$|^\.circleci/|(^|/)(azure|bitbucket)-pipelines\.yml$|(^|/)\.(travis|appveyor)\.yml$)");
    static const QRegularExpression commit = pattern(R"((^|/)\.pre-commit-config\.yaml$|(^|/)\.husky/)");
    if (ci.match(path).hasMatch()) {
        return tr("Changes what CI runs.");
    }
    return commit.match(path).hasMatch() ? tr("Changes what runs on every commit.") : QString();
}

/// 整個檔案都在說要裝什麼 / Files that are all about what gets installed.
bool isPackageList(const QString& path) {
    static const QRegularExpression lists = pattern(R"((^|/)((requirements|constraints)[^/]*\.(txt|in)|Pipfile(\.lock)?|environment\.ya?ml|(poetry|uv|pdm|yarn)\.lock|package-lock\.json|pnpm-lock\.yaml|setup\.py)$|(^|/)requirements/[^/]+\.(txt|in)$)");
    return lists.match(path).hasMatch();
}

/// 這一行屬於哪個設定，例如 project.dependencies；往上找到最近的名稱與區段
/// The setting a line belongs to, such as project.dependencies: the nearest name and section above it.
QString settingAt(const QStringList& lines, int line) {
    static const QRegularExpression section(QStringLiteral(R"(^\s*\[+([^\]]+)\]+\s*(#.*)?$)"));
    static const QRegularExpression name(QStringLiteral(R"(^([A-Za-z0-9_.-]+)\s*=)"));
    QString key;
    for (int i = std::min<int>(line, static_cast<int>(lines.size()) - 1); i >= 0; --i) {
        if (const auto found = section.match(lines.at(i)); found.hasMatch()) {
            return found.captured(1).trimmed() + u'.' + key;
        }
        if (const auto found = name.match(lines.at(i)); key.isEmpty() && found.hasMatch()) {
            key = found.captured(1);
        }
    }
    return key;
}

/// package.json：最近的上層名稱 / package.json: the nearest enclosing name.
QString objectAt(const QStringList& lines, int line) {
    static const QRegularExpression opened(QStringLiteral(R"j(^\s*"([^"]+)"\s*:\s*\{)j"));
    for (int i = std::min<int>(line, static_cast<int>(lines.size()) - 1); i >= 0; --i) {
        if (const auto found = opened.match(lines.at(i)); found.hasMatch()) {
            return found.captured(1);
        }
    }
    return {};
}

bool isDependencySetting(const QString& file, const QStringList& lines, int line) {
    if (file == QLatin1String("package.json")) {
        return objectAt(lines, line).endsWith(QStringLiteral("ependencies"));
    }
    static const QRegularExpression settings = pattern(R"(^project\.(dependencies|requires-python)$|^(project\.optional-dependencies|dependency-groups|build-system)\.|^tool\.(poetry|pdm|uv|hatch)\b.*(dependencies|sources|index)|(install|extras|python)_requires$|^options\.extras_require\.)");
    return settings.match(settingAt(lines, line)).hasMatch();
}

std::optional<int> firstDependencyLine(const QString& file, const QStringList& before, const QStringList& after, const QList<DiffHunk>& changes) {
    for (const DiffHunk& change : changes) {
        for (int i = 0; i < change.currentCount; ++i) {
            if (!after.value(change.currentStart + i).trimmed().isEmpty() && isDependencySetting(file, after, change.currentStart + i)) {
                return change.currentStart + i;
            }
        }
        for (int i = 0; i < change.baseCount; ++i) {
            if (!before.value(change.baseStart + i).trimmed().isEmpty() && isDependencySetting(file, before, change.baseStart + i)) {
                return change.currentStart;
            }
        }
    }
    return std::nullopt;
}

bool isTestFile(const QString& path) {
    static const QRegularExpression tests = pattern(R"((^|/)(tests?/.*|test_[^/]*|[^/]*_test|tests)\.py$)");
    return tests.match(path).hasMatch();
}

bool skipsTests(const QString& line) {
    static const QRegularExpression skip(QStringLiteral(R"(\bmark\.(skip|skipif|xfail)\b|\bpytest\.(skip|xfail)\s*\(|\bunittest\.(skip\w*|expectedFailure)\b|^\s*@(skip|skipIf|skipUnless|expectedFailure)\b|\.skipTest\s*\()"));
    // 大部分的行一眼就能排除，不必用規則比對 / Most lines are ruled out at a glance, without the expression.
    return (line.contains(u"skip") || line.contains(u"xfail") || line.contains(u"expectedFailure")) && skip.match(line).hasMatch();
}

struct FoundTest {
    QString name;
    QString function;
    int line = 0;
};

QList<FoundTest> testsIn(const QStringList& lines) {
    static const QRegularExpression definition(QStringLiteral(R"(^(\s*)(?:async\s+)?(def|class)\s+(\w+))"));
    QList<FoundTest> tests;
    QString owner;
    qsizetype ownerIndent = -1;
    for (int i = 0; i < lines.size(); ++i) {
        const auto found = definition.match(lines.at(i));
        if (!found.hasMatch()) {
            continue;
        }
        const qsizetype indent = found.capturedLength(1);
        if (indent <= ownerIndent) {
            owner.clear();
            ownerIndent = -1;
        }
        const QString name = found.captured(3);
        if (found.capturedView(2) == u"class") {
            owner = name;
            ownerIndent = indent;
        } else if (name.startsWith(QStringLiteral("test"))) {
            tests.append({owner.isEmpty() ? name : owner + QStringLiteral("::") + name, name, i});
        }
    }
    return tests;
}

/// 並排時和左邊這一行同一列的右邊那一行，超過就是最後一行 / The right line in the same row as this left line, or the last one of the change.
int besideOldLine(const DiffHunk& change, int line) {
    return change.currentStart + std::clamp(line - change.baseStart, 0, std::max(change.currentCount - 1, 0));
}

bool isInside(const QList<DiffHunk>& changes, int line) {
    return std::any_of(changes.cbegin(), changes.cend(), [line](const DiffHunk& change) { return line >= change.currentStart && line < change.currentStart + change.currentCount; });
}

/// 右邊這幾行裡新寫的、會略過測試的那幾行 / The lines that this change wrote and that skip a test.
void addSkippedTests(QList<ReviewHint>& hints, const QStringList& before, const QStringList& after, const DiffHunk& change) {
    for (int i = change.currentStart; i < change.currentStart + change.currentCount; ++i) {
        const QString line = after.value(i).trimmed();
        // 只是縮排或位置變了的不算 / One that was only moved or indented does not count.
        const QStringList old = skipsTests(line) ? before.mid(change.baseStart, change.baseCount) : QStringList();
        if (skipsTests(line) && std::none_of(old.cbegin(), old.cend(), [&line](const QString& each) { return each.trimmed() == line; })) {
            hints.append({ReviewHint::Kind::SkippedTest, i, tr("Skips a test: %1").arg(line.left(kMaxCodeChars))});
        }
    }
}

}  // namespace

QList<ReviewHint> textHints(const QString& path, const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    QList<ReviewHint> hints;
    const int first = changes.isEmpty() ? -1 : changes.first().currentStart;
    if (const QString reason = automationReason(path); !reason.isEmpty()) {
        hints.append({ReviewHint::Kind::Automation, first, reason});
    }
    const QString file = QFileInfo(path).fileName();
    const bool settings = file == QLatin1String("pyproject.toml") || file == QLatin1String("setup.cfg") || file == QLatin1String("package.json");
    if (isPackageList(path)) {
        hints.append({ReviewHint::Kind::Dependencies, first, tr("Changes which packages are installed.")});
    } else if (settings) {
        if (const std::optional<int> line = firstDependencyLine(file, before.split(u'\n'), after.split(u'\n'), changes)) {
            hints.append({ReviewHint::Kind::Dependencies, *line, tr("Changes which packages are installed.")});
        }
    }
    if (path.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive) && !changes.isEmpty()) {
        const QStringList oldLines = before.split(u'\n');
        const QStringList lines = after.split(u'\n');
        for (const DiffHunk& change : changes) {
            addSkippedTests(hints, oldLines, lines, change);
        }
    }
    return hints;
}

TestChanges testChanges(const QString& oldPath, const QString& path, const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    TestChanges result;
    const QList<FoundTest> old = isTestFile(oldPath) ? testsIn(before.split(u'\n')) : QList<FoundTest>();
    const QList<FoundTest> current = isTestFile(path) ? testsIn(after.split(u'\n')) : QList<FoundTest>();
    QHash<QString, int> left;
    QSet<QString> kept;
    for (const FoundTest& test : old) {
        ++left[test.function];
    }
    for (const FoundTest& test : current) {
        kept.insert(test.name);
        if (--left[test.function] < 0) {
            result.gained.append(test.function);
        }
    }
    for (const FoundTest& test : old) {
        if (left.value(test.function) > 0 && !kept.contains(test.name)) {
            --left[test.function];
            const auto change = std::find_if(changes.cbegin(), changes.cend(), [&test](const DiffHunk& each) { return test.line >= each.baseStart && test.line < each.baseStart + each.baseCount; });
            result.lost.append({test.name, change != changes.cend() ? besideOldLine(*change, test.line) : -1});
        }
    }
    return result;
}

QList<ReviewHint> lostTestHints(const QList<TestChanges::Lost>& lost, QStringList& gained) {
    QList<ReviewHint> hints;
    for (const TestChanges::Lost& test : lost) {
        if (!gained.removeOne(test.name.section(QStringLiteral("::"), -1)) && hints.size() < kMaxLostTests) {
            hints.append({ReviewHint::Kind::RemovedTest, test.line, tr("The test %1 was removed or renamed.").arg(test.name)});
        }
    }
    return hints;
}

QList<ReviewHint> problemHints(const QList<Diagnostic>& problems, const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    QList<ReviewHint> hints;
    QStringList lines;
    QSet<QString> removed;
    for (const Diagnostic& problem : problems) {
        const int line = problem.range.start.line;
        const bool matters = problem.severity == DiagnosticSeverity::Error || problem.severity == DiagnosticSeverity::Warning;
        if (!matters || !isInside(changes, line)) {
            continue;
        }
        if (lines.isEmpty()) {
            lines = after.split(u'\n');
            const QStringList old = before.split(u'\n');
            for (const DiffHunk& change : changes) {
                for (const QString& each : old.mid(change.baseStart, change.baseCount)) {
                    removed.insert(each.trimmed());
                }
            }
        }
        if (!removed.contains(lines.value(line).trimmed())) {
            hints.append({ReviewHint::Kind::Problem, line, tr("Problem in new code: %1").arg(problem.message.section(u'\n', 0, 0).simplified())});
        }
    }
    return hints;
}

QList<ReviewHint> coverageHints(const QList<CoverageMark>& marks, const QList<DiffHunk>& changes) {
    QList<ReviewHint> hints;
    for (const DiffHunk& change : changes) {
        int first = -1;
        int last = -1;
        const auto close = [&] {
            if (first >= 0) {
                hints.append({ReviewHint::Kind::NotRun, first, first == last ? tr("Did not run when coverage was last measured.")
                                                                             : tr("Lines %1 to %2 did not run when coverage was last measured.").arg(first + 1).arg(last + 1)});
            }
            first = -1;
        };
        for (int i = change.currentStart; i < change.currentStart + change.currentCount; ++i) {
            const CoverageMark mark = marks.value(i, CoverageMark::None);
            if (mark == CoverageMark::Missing) {
                first = first < 0 ? i : first;
                last = i;
            } else if (mark != CoverageMark::None) {
                close();
            }
        }
        close();
    }
    return hints;
}

}  // namespace je
