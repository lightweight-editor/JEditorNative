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

bool skipsTests(QStringView line, qsizetype start) {
    static const QRegularExpression skip(QStringLiteral(R"(\bmark\.(skip|skipif|xfail)\b|\bpytest\.(skip|xfail)\s*\(|\bunittest\.(skip\w*|expectedFailure)\b|^\s*@(skip|skipIf|skipUnless|expectedFailure)\b|\.skipTest\s*\()"));
    // 大部分的行一眼就能排除，不必用規則比對 / Most lines are ruled out at a glance, without the expression.
    const QStringView code = line.sliced(start);
    return (code.contains(u"skip") || code.contains(u"xfail") || code.contains(u"expectedFailure")) && skip.matchView(line, start).hasMatch();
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

// 多行字串可能從修改範圍外開始。兩側各掃一次，只在改動的行找提示。
// A multiline string can start outside a hunk. Scan each side once, checking for hints only on changed lines.
class PythonScanner {
public:
    explicit PythonScanner(QStringView text) : rest_(text) {}

    void visit(int start, int count, const auto& report) {
        static const QRegularExpression directive = pattern(
            R"(#\s*(?:(?:(?:ruff|flake8)\s*:\s*)?noqa\b(?:\s*:\s*[a-z]+\d*(?:\s*,\s*[a-z]+\d*)*)?|(?:type|pyright)\s*:\s*ignore\b(?:\s*\[[^\]#]*\])?))");
        for (; line_ < start + count && !rest_.isEmpty(); ++line_) {
            const qsizetype end = rest_.indexOf(u'\n');
            const QStringView line = end < 0 ? rest_ : rest_.first(end);
            rest_ = end < 0 ? QStringView{} : rest_.sliced(end + 1);
            bool skipped = false;
            const qsizetype comment = scan(line, line_ >= start ? &skipped : nullptr);
            if (skipped) {
                report(line_, ReviewHint::Kind::SkippedTest, line.first(comment).trimmed());
            }
            if (line_ >= start && comment < line.size()) {
                for (auto it = directive.globalMatchView(line.sliced(comment)); it.hasNext();) {
                    report(line_, ReviewHint::Kind::SuppressedDiagnostic, it.next().capturedView());
                }
            }
        }
    }

private:
    qsizetype scan(QStringView line, bool* skipped) {
        constexpr qsizetype kTriple = 3;
        qsizetype code = 0;
        for (qsizetype i = 0; i < line.size();) {
            const QChar ch = line.at(i);
            if (!quote_.isEmpty()) {
                if (ch == u'\\') {
                    i += 2;
                    if (i > line.size()) {
                        return line.size();
                    }
                } else if (ch == quote_.front() && line.sliced(i).startsWith(quote_)) {
                    i += quote_.size();
                    quote_ = {};
                    code = i;
                } else {
                    ++i;
                }
            } else if (ch == u'#' || ch == u'\'' || ch == u'"') {
                if (skipped && !*skipped) {
                    *skipped = skipsTests(line.first(i), code);
                }
                if (ch == u'#') {
                    return i;
                }
                const bool triple = line.sliced(i).startsWith(u"'''") || line.sliced(i).startsWith(u"\"\"\"");
                quote_ = line.sliced(i, triple ? kTriple : 1);
                i += quote_.size();
            } else {
                ++i;
            }
        }
        if (skipped && !*skipped && quote_.isEmpty()) {
            *skipped = skipsTests(line, code);
        }
        if (quote_.size() == 1) {
            quote_ = {};
        }
        return line.size();
    }

    QStringView rest_;
    QStringView quote_;
    int line_ = 0;
};

void addPythonHints(QList<ReviewHint>& hints, QStringView before, QStringView after, const QList<DiffHunk>& changes) {
    PythonScanner old(before);
    PythonScanner current(after);
    for (const DiffHunk& change : changes) {
        QHash<QStringView, int> unmatchedOldHints;
        old.visit(change.baseStart, change.baseCount, [&](int, ReviewHint::Kind, QStringView text) { ++unmatchedOldHints[text]; });
        current.visit(change.currentStart, change.currentCount, [&](int line, ReviewHint::Kind kind, QStringView text) {
            auto found = unmatchedOldHints.find(text);
            if (found != unmatchedOldHints.end() && found.value() > 0) {
                --found.value();
                return;
            }
            const QString format = kind == ReviewHint::Kind::SkippedTest ? tr("Skips a test: %1") : tr("Suppresses diagnostics: %1");
            hints.append({kind, line, format.arg(text.left(kMaxCodeChars))});
        });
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
    if (path.endsWith(u".py", Qt::CaseInsensitive) || path.endsWith(u".pyi", Qt::CaseInsensitive)) {
        addPythonHints(hints, before, after, changes);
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
