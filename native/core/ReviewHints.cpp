#include "core/ReviewHints.h"

#include "core/JsonPathInternal.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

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

QStringView takeLine(QStringView& rest) {
    const qsizetype end = rest.indexOf(u'\n');
    const QStringView line = end < 0 ? rest : rest.first(end);
    rest = end < 0 ? QStringView{} : rest.sliced(end + 1);
    return line;
}

struct PackageField {
    int first;
    int last;
};

QList<PackageField> packageFields(QStringView text, const QSet<QString>& changed) {
    QList<jsonpath::Node> nodes;
    JsonPathError error;
    const std::atomic_bool cancelled{false};
    if (text.isEmpty() || !jsonpath::parseDocument(text, false, &nodes, error, cancelled)) {
        return {};
    }
    QList<PackageField> fields;
    for (int i = 1; i < nodes.constFirst().after; i = nodes.at(i).after) {
        const auto& node = nodes.at(i);
        if (changed.contains(node.key)) {
            const auto keyEnd = text.lastIndexOf(u'"', node.start - 1);
            const int line = node.line - 1;
            fields.append({line - static_cast<int>(text.sliced(keyEnd, node.start - keyEnd).count(u'\n')),
                           line + static_cast<int>(text.sliced(node.start, node.end - node.start).count(u'\n'))});
        }
    }
    return fields;
}

std::optional<int> changedFieldLine(const QList<PackageField>& fields, int start, int count) {
    for (const auto& field : fields) {
        const int line = std::max(start, field.first);
        if (line <= field.last && line < start + count) {
            return line;
        }
    }
    return std::nullopt;
}

std::optional<int> packageDependencyLine(const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    static constexpr QStringView keys[] = {u"dependencies", u"devDependencies", u"peerDependencies", u"optionalDependencies",
                                           u"bundleDependencies", u"bundledDependencies"};
    const QJsonObject old = QJsonDocument::fromJson(before.toUtf8()).object();
    const QJsonObject current = QJsonDocument::fromJson(after.toUtf8()).object();
    QSet<QString> changed;
    for (const auto key : keys) {
        if (old.value(key) != current.value(key)) {
            changed.insert(key.toString());
        }
    }
    if (changed.isEmpty()) {
        return std::nullopt;
    }
    const auto added = packageFields(after, changed);
    const auto removed = packageFields(before, changed);
    for (const DiffHunk& change : changes) {
        if (const auto line = changedFieldLine(added, change.currentStart, change.currentCount)) {
            return line;
        }
        if (changedFieldLine(removed, change.baseStart, change.baseCount)) {
            return change.currentStart;
        }
    }
    return std::nullopt;
}

class DependencySettings {
public:
    DependencySettings(QStringView text, bool setup) : rest_(text), setup_(setup) {}

    std::optional<int> firstChangedLine(int start, int count) {
        while (line_ < start + count && !rest_.isEmpty()) {
            const int number = line_++;
            if (isDependency(takeLine(rest_)) && number >= start) {
                return number;
            }
        }
        return std::nullopt;
    }

private:
    static QString settingPath(QStringView path) {
        QString result;
        for (QStringView part : path.tokenize(u'.')) {
            part = part.trimmed();
            if (part.size() >= 2 && (part.front() == u'"' || part.front() == u'\'') && part.front() == part.back()) {
                part = part.sliced(1, part.size() - 2);
            }
            if (!result.isEmpty()) {
                result += u'.';
            }
            result += part;
        }
        return result;
    }

    bool isDependency(QStringView line) {
        static const QRegularExpression section(QStringLiteral(R"(^\[+([^\]]+)\]+\s*([#;].*)?$)"));
        static const QRegularExpression name(QStringLiteral(R"j(^((?:"[^"]*"|'[^']*'|[A-Za-z0-9_. \t-])+)[:=])j"));
        static const QRegularExpression settings = pattern(R"(^project\.(dependencies|requires-python)$|^(project\.optional-dependencies|dependency-groups|build-system)\.|^tool\.(poetry|pdm|uv|hatch)\b.*(dependencies|sources|index)|(install|extras|python)_requires$|^options\.extras_require\.)");
        const QStringView text = line.trimmed();
        if (text.isEmpty() || text.startsWith(u'#') || (setup_ && text.startsWith(u';'))) {
            return false;
        }
        const qsizetype indent = text.data() - line.data();
        if (setup_ && optionIndent_ >= 0 && indent > optionIndent_) {
            return dependency_;
        }
        if (const auto header = section.matchView(text); header.hasMatch()) {
            prefix_ = settingPath(header.capturedView(1)) + u'.';
            optionIndent_ = -1;
            dependency_ = settings.match(prefix_).hasMatch();
        } else if (const auto key = name.matchView(text); key.hasMatch()) {
            optionIndent_ = indent;
            dependency_ = settings.match(prefix_ + settingPath(key.capturedView(1))).hasMatch();
        }
        return dependency_;
    }

    QStringView rest_;
    bool setup_;
    int line_ = 0;
    QString prefix_;
    qsizetype optionIndent_ = -1;
    bool dependency_ = false;
};

std::optional<int> firstDependencyLine(const QString& file, const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    if (file == u"package.json") {
        return packageDependencyLine(before, after, changes);
    }
    DependencySettings old(before, file == u"setup.cfg");
    DependencySettings current(after, file == u"setup.cfg");
    for (const DiffHunk& change : changes) {
        if (const auto line = current.firstChangedLine(change.currentStart, change.currentCount)) {
            return line;
        }
        if (old.firstChangedLine(change.baseStart, change.baseCount)) {
            return change.currentStart;
        }
    }
    return std::nullopt;
}

bool isTestFile(const QString& path) {
    static const QRegularExpression tests = pattern(R"((^|/)(tests?/.*|test_[^/]*|[^/]*_test|tests)\.py$)");
    return tests.match(path).hasMatch();
}

struct TestHintCandidates {
    qsizetype exclusionOffset;
    bool skip;
};

std::optional<ReviewHint::Kind> testHint(QStringView line, qsizetype start, TestHintCandidates candidates) {
    static const QRegularExpression excluded(QStringLiteral(R"(^\s*(?:[^\W\d]\w*\s*\.\s*)*__test__\s*=\s*False\s*;?\s*$)"), QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression skip(QStringLiteral(
        R"(\bmark\.(?:skip|skipif|xfail)\b|(?<![\w.])pytest\.(?:(?<optional>importorskip)|skip|xfail)\s*\()"
        R"(|(?:(?<![\w.])unittest\.|^\s*@)(?:skip|skipIf|skipUnless|expectedFailure)\b|\.skipTest\s*\()"
        R"(|\braise\s+(?:unittest\.)?SkipTest(?=\s*(?:\(|;|$|from\b)))"), QRegularExpression::UseUnicodePropertiesOption);
    if (start == 0 && candidates.exclusionOffset >= 0 && candidates.exclusionOffset < line.size() && excluded.matchView(line).hasMatch()) {
        return ReviewHint::Kind::ExcludedTest;
    }
    if (candidates.skip) {
        if (const auto match = skip.matchView(line, start); match.hasMatch()) {
            return match.hasCaptured(u"optional") ? ReviewHint::Kind::OptionalImport : ReviewHint::Kind::SkippedTest;
        }
    }
    return std::nullopt;
}

struct FoundTest {
    QString name;
    int line = 0;
};

QStringView functionName(QStringView name) {
    return name.sliced(name.lastIndexOf(u':') + 1);
}

// 括號裡的註解和換行不算基底類別。括號外只有反斜線能讓宣告接到下一行。
// Comments and newlines inside parentheses are not bases. Outside, only a backslash joins lines.
QStringView skipDeclarationSpace(QStringView text, bool insideBases = false) {
    constexpr QStringView kJoinLf = u"\\\n";
    constexpr QStringView kJoinCrlf = u"\\\r\n";
    while (!text.isEmpty()) {
        const auto ch = text.front();
        if (ch.isSpace() && (insideBases || ch != u'\n')) {
            text = text.sliced(1);
        } else if (insideBases && ch == u'#') {
            takeLine(text);
        } else if (ch == u'\\' && text.startsWith(kJoinLf)) {
            text = text.sliced(kJoinLf.size());
        } else if (ch == u'\\' && text.startsWith(kJoinCrlf)) {
            text = text.sliced(kJoinCrlf.size());
        } else {
            break;
        }
    }
    return text;
}

bool hasNoBases(QStringView suffix) {
    suffix = skipDeclarationSpace(suffix);
    if (suffix.startsWith(u'(')) {
        suffix = skipDeclarationSpace(suffix.sliced(1), true);
        if (!suffix.startsWith(u')')) {
            return false;
        }
        suffix = skipDeclarationSpace(suffix.sliced(1));
    }
    return suffix.startsWith(u':');
}

class TestInventory {
public:
    void statement(qsizetype indent) {
        while (!classes_.isEmpty() && indent <= classes_.constLast().indent) {
            const auto closed = classes_.takeLast();
            prefix_.truncate(closed.parentLength);
            if (closed.indent == parent().bodyIndent && closed.first < tests_.size()) {
                parent().children.insert(closed.name, {closed.first, tests_.size()});
            }
        }
        if (parent().bodyIndent < 0) {
            parent().bodyIndent = indent;
        }
    }

    void enterClass(qsizetype indent, const QString& name, QStringView suffix) {
        // 帶基底類別的宣告可能繼承原有的測試。條件分支裡的宣告也不一定會執行。
        // A subclass can inherit the original tests. A conditional declaration might never run.
        auto& siblings = parent().children;
        if (indent == parent().bodyIndent && siblings.contains(name) && hasNoBases(suffix)) {
            for (const auto& previous : siblings.values(name)) {
                for (auto i = previous.first; i < previous.end; ++i) {
                    tests_[i].name.clear();
                }
            }
            siblings.remove(name);
            replaced_ = true;
        }
        classes_.append({indent, prefix_.size(), tests_.size(), name, -1, {}});
        prefix_.append(name).append(QStringLiteral("::"));
    }

    void add(const QString& name, int line) {
        tests_.append({prefix_.isEmpty() ? name : prefix_ + name, line});
    }

    QList<FoundTest> finish() {
        if (replaced_) {
            tests_.removeIf([](const FoundTest& test) { return test.name.isEmpty(); });
        }
        return std::move(tests_);
    }

private:
    struct Range {
        qsizetype first = 0;
        qsizetype end = 0;
    };
    struct Scope {
        qsizetype indent;
        qsizetype parentLength;
        qsizetype first;
        QString name;
        qsizetype bodyIndent;
        QMultiHash<QString, Range> children;
    };

    Scope& parent() { return classes_.isEmpty() ? module_ : classes_.last(); }

    Scope module_{};
    QList<Scope> classes_;
    QString prefix_;
    QList<FoundTest> tests_;
    bool replaced_ = false;
};

int lostTestLine(const QList<DiffHunk>& changes, int line, bool testFile) {
    int unchangedLineOffset = 0;
    for (const DiffHunk& change : changes) {
        if (line < change.baseStart) {
            break;
        }
        const int baseEnd = change.baseStart + change.baseCount;
        if (line < baseEnd) {
            return change.currentStart + std::min(line - change.baseStart, std::max(change.currentCount - 1, 0));
        }
        unchangedLineOffset = change.currentStart + change.currentCount - baseEnd;
    }
    return testFile && !changes.isEmpty() ? line + unchangedLineOffset : -1;
}

bool isInside(const QList<DiffHunk>& changes, int line) {
    return std::any_of(changes.cbegin(), changes.cend(), [line](const DiffHunk& change) { return line >= change.currentStart && line < change.currentStart + change.currentCount; });
}

class PythonScanner {
public:
    PythonScanner(QStringView text, bool testFile) : rest_(text), testFile_(testFile) {}

    QList<FoundTest> tests(QHash<int, QString>* localTests = nullptr) {
        TestInventory inventory;
        qsizetype functionIndent = -1;
        for (; !rest_.isEmpty(); ++line_) {
            const auto source = rest_;
            const QStringView line = takeLine(rest_);
            const QStringView code = statementStart(line);
            if (code.isEmpty()) {
                continue;
            }
            const qsizetype indent = code.data() - line.data();
            const bool local = functionIndent >= 0 && indent > functionIndent;
            if (local && !localTests) {
                continue;
            }
            if (!local) {
                functionIndent = -1;
                inventory.statement(indent);
            }
            const std::u16string_view statement(code.utf16(), static_cast<std::size_t>(code.size()));
            if (!statement.starts_with(u"def") && !statement.starts_with(u"class") && !statement.starts_with(u"async")) {
                continue;
            }
            // 在副本上往前看，掃描器仍逐行追蹤縮排、引號和行號。
            // Look ahead on a separate view. The scanner still tracks indentation, quotes and line numbers.
            const auto found = declaration(source.sliced(indent));
            if (!found) {
                continue;
            }
            const bool isTest = !found->isClass && found->name.startsWith(u"test");
            if (local) {
                if (isTest) {
                    localTests->insert(line_, found->name);
                }
            } else if (found->isClass) {
                inventory.enterClass(indent, found->name, found->suffix);
            } else {
                functionIndent = indent;
                if (isTest) {
                    inventory.add(found->name, line_);
                }
            }
        }
        return inventory.finish();
    }

    void visit(int start, int count, const auto& report) {
        static const QRegularExpression directive = pattern(
            R"(#\s*(?:(?:(?:ruff|flake8)\s*:\s*)?noqa\b(?:\s*:\s*[a-z]+\d*(?:\s*,\s*[a-z]+\d*)*)?|(?:type|pyright)\s*:\s*ignore\b(?:\s*\[[^\]#]*\])?))");
        for (; line_ < start + count && !rest_.isEmpty(); ++line_) {
            const QStringView line = takeLine(rest_);
            const bool changed = line_ >= start;
            const TestHintCandidates candidates{
                changed && testFile_ ? line.indexOf(u"__test__") : -1,
                changed && (line.contains(u"skip") || line.contains(u"xfail") || line.contains(u"expectedFailure") || line.contains(u"SkipTest"))};
            std::optional<ReviewHint::Kind> kind;
            const qsizetype comment = scan(line, candidates, candidates.exclusionOffset >= 0 || candidates.skip ? &kind : nullptr);
            if (kind) {
                report(line_, *kind, line.first(comment).trimmed());
            }
            if (changed && comment < line.size()) {
                for (auto it = directive.globalMatchView(line.sliced(comment)); it.hasNext();) {
                    report(line_, ReviewHint::Kind::SuppressedDiagnostic, it.next().capturedView());
                }
            }
        }
    }

private:
    struct Declaration {
        bool isClass;
        QString name;
        QStringView suffix;
    };

    static bool takeKeyword(QStringView& header, QStringView word) {
        if (!header.startsWith(word)) {
            return false;
        }
        const auto suffix = header.sliced(word.size());
        const auto next = skipDeclarationSpace(suffix);
        if (next.size() == suffix.size()) {
            return false;
        }
        header = next;
        return true;
    }

    static std::optional<Declaration> declaration(QStringView header) {
        const bool isAsync = takeKeyword(header, u"async");
        const bool isClass = !isAsync && takeKeyword(header, u"class");
        if (!isClass && !takeKeyword(header, u"def")) {
            return std::nullopt;
        }
        constexpr char16_t kLastAscii = 0x7f;
        qsizetype length = 0;
        for (const QChar ch : header) {
            if (ch.unicode() > kLastAscii) {
                static const QRegularExpression identifier(QStringLiteral(R"(^[_\p{XID_Start}]\p{XID_Continue}*)"));
                auto rest = header;
                const auto spelling = identifier.matchView(takeLine(rest)).capturedView();
                if (spelling.isEmpty()) {
                    return std::nullopt;
                }
                return Declaration{isClass, spelling.toString().normalized(QString::NormalizationForm_KC), header.sliced(spelling.size())};
            }
            if (ch != u'_' && !ch.isLetter() && (length == 0 || !ch.isDigit())) {
                break;
            }
            ++length;
        }
        if (length == 0) {
            return std::nullopt;
        }
        const auto spelling = header.first(length);
        const QString name = isClass || spelling.startsWith(u"test") ? spelling.toString() : QString();
        return Declaration{isClass, name, header.sliced(length)};
    }

    QStringView statementStart(QStringView line) {
        const bool continued = !quote_.isEmpty() || bracketDepth_ > 0 || joined_;
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
        const qsizetype comment = scan<true>(line, {}, nullptr);
        joined_ = comment == line.size() && line.endsWith(u'\\');
        return continued ? QStringView{} : line.first(comment).trimmed();
    }

    template<bool inventory = false>
    qsizetype scan(QStringView line, TestHintCandidates candidates, std::optional<ReviewHint::Kind>* kind) {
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
                if (kind && !*kind) {
                    *kind = testHint(line.first(i), code, candidates);
                }
                if (ch == u'#') {
                    return i;
                }
                const bool triple = line.sliced(i).startsWith(u"'''") || line.sliced(i).startsWith(u"\"\"\"");
                quote_ = line.sliced(i, triple ? kTriple : 1);
                i += quote_.size();
            } else {
                if constexpr (inventory) {
                    if (ch == u'(' || ch == u'[' || ch == u'{') {
                        ++bracketDepth_;
                    } else if (bracketDepth_ > 0 && (ch == u')' || ch == u']' || ch == u'}')) {
                        --bracketDepth_;
                    }
                }
                ++i;
            }
        }
        if (kind && !*kind && quote_.isEmpty()) {
            *kind = testHint(line, code, candidates);
        }
        if (quote_.size() == 1) {
            quote_ = {};
        }
        return line.size();
    }

    QStringView rest_;
    QStringView quote_;
    qsizetype bracketDepth_ = 0;
    int line_ = 0;
    bool joined_ = false;
    bool testFile_;
};

QString pythonHintFormat(ReviewHint::Kind kind) {
    switch (kind) {
    case ReviewHint::Kind::SkippedTest:
        return tr("Skips a test: %1");
    case ReviewHint::Kind::OptionalImport:
        return tr("Skips tests if an import fails: %1");
    case ReviewHint::Kind::ExcludedTest:
        return tr("May exclude tests from pytest collection: %1");
    case ReviewHint::Kind::SuppressedDiagnostic:
        return tr("Suppresses diagnostics: %1");
    default:
        Q_UNREACHABLE();
    }
}

void addPythonHints(QList<ReviewHint>& hints, QStringView before, QStringView after, const QList<DiffHunk>& changes, bool testFile) {
    PythonScanner old(before, testFile);
    PythonScanner current(after, testFile);
    for (const DiffHunk& change : changes) {
        QHash<QStringView, int> unmatchedOldHints;
        old.visit(change.baseStart, change.baseCount, [&](int, ReviewHint::Kind, QStringView text) { ++unmatchedOldHints[text]; });
        current.visit(change.currentStart, change.currentCount, [&](int line, ReviewHint::Kind kind, QStringView text) {
            auto found = unmatchedOldHints.find(text);
            if (found != unmatchedOldHints.end() && found.value() > 0) {
                --found.value();
                return;
            }
            hints.append({kind, line, pythonHintFormat(kind).arg(text.left(kMaxCodeChars))});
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
    } else if (settings && !changes.isEmpty()) {
        if (const auto line = firstDependencyLine(file, before, after, changes)) {
            hints.append({ReviewHint::Kind::Dependencies, *line, tr("Changes which packages are installed.")});
        }
    }
    if (path.endsWith(u".py", Qt::CaseInsensitive) || path.endsWith(u".pyi", Qt::CaseInsensitive)) {
        addPythonHints(hints, before, after, changes, isTestFile(path));
    }
    return hints;
}

TestChanges testChanges(const QString& oldPath, const QString& path, const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    TestChanges result;
    const bool testFile = isTestFile(path);
    const auto testsBefore = isTestFile(oldPath) ? PythonScanner(before, true).tests() : QList<FoundTest>();
    QHash<int, QString> localTests;
    const auto testsAfter = testFile ? PythonScanner(after, true).tests(testsBefore.isEmpty() ? nullptr : &localTests) : QList<FoundTest>();
    constexpr int kStillPresent = -1;
    QHash<QStringView, int> lastLine;
    lastLine.reserve(std::max(testsBefore.size(), testsAfter.size()));
    for (const auto& test : testsBefore) {
        lastLine.insert(test.name, test.line);
    }
    for (const auto& test : testsAfter) {
        const auto known = lastLine.size();
        lastLine.insert(test.name, kStillPresent);
        if (lastLine.size() > known) {
            result.gained.append(test.name);
        }
    }
    for (const auto& test : testsBefore) {
        if (lastLine.value(test.name) == test.line) {
            const int line = lostTestLine(changes, test.line, testFile);
            const auto local = localTests.constFind(line);
            result.lost.append({test.name, line, local != localTests.cend() && local.value() == functionName(test.name)});
        }
    }
    return result;
}

namespace {

struct TestCount {
    int added = 0;
    int matched = 0;
};

using TestCounts = QHash<QStringView, TestCount>;

bool takeTest(TestCounts& counts, QStringView name) {
    auto it = counts.find(name);
    if (it == counts.end()) {
        return false;
    }
    if (++it->matched == it->added) {
        counts.erase(it);
    }
    return true;
}

void matchNames(QList<TestChanges>& files, TestCounts& remaining, const auto& key) {
    // 原處有同名的區域函式時，另一個同名測試更可能才是被搬走的那個。
    // A local definition at the old line makes another test of the same name the likelier move.
    for (bool nested : {false, true}) {
        for (auto& file : files) {
            if (remaining.isEmpty()) {
                return;
            }
            file.lost.removeIf([&](const TestChanges::Lost& test) {
                return test.insideFunction == nested && takeTest(remaining, key(test.name));
            });
        }
    }
}

void matchClassRenames(QList<TestChanges>& files, TestCounts& remaining) {
    for (auto& file : files) {
        if (remaining.isEmpty()) {
            break;
        }
        if (file.lost.isEmpty() || file.gained.isEmpty()) {
            continue;
        }
        QHash<QStringView, QList<std::pair<int, QStringView>>> local;
        for (const auto& name : std::as_const(file.gained)) {
            const auto count = remaining.constFind(name);
            if (count != remaining.cend()) {
                local[functionName(name)].emplaceBack(count->matched, name);
            }
        }
        // 優先用還沒配對的名稱，讓已搬移的同名方法能留給其他檔案。完整名稱打破平手。
        // Leave names already used for moves available to other files. Break ties by full name.
        for (auto& choices : local) {
            std::sort(choices.rbegin(), choices.rend());
        }
        for (bool nested : {false, true}) {
            file.lost.removeIf([&](const TestChanges::Lost& test) {
                if (test.insideFunction != nested) {
                    return false;
                }
                auto choices = local.find(functionName(test.name));
                return choices != local.end() && !choices->isEmpty() && takeTest(remaining, choices->takeLast().second);
            });
        }
    }
}

TestCounts unmatchedFunctions(QList<TestChanges>& files) {
    qsizetype changedFiles = 0;
    qsizetype additions = 0;
    for (const auto& file : std::as_const(files)) {
        if (!file.lost.isEmpty() || !file.gained.isEmpty()) {
            ++changedFiles;
            additions += file.gained.size();
        }
    }
    // 同檔的完整名稱已經比過了。只有一個檔案變動時，只剩類別改名。
    // A single file already matched its qualified names in testChanges. Only class renames remain.
    TestCounts remaining;
    remaining.reserve(additions);
    for (const auto& file : std::as_const(files)) {
        for (const auto& name : file.gained) {
            ++remaining[changedFiles == 1 ? functionName(name) : QStringView(name)].added;
        }
    }
    if (changedFiles == 1 || remaining.isEmpty()) {
        return remaining;
    }
    matchNames(files, remaining, [](QStringView name) { return name; });
    matchClassRenames(files, remaining);
    TestCounts functions;
    for (auto it = remaining.cbegin(); it != remaining.cend(); ++it) {
        functions[functionName(it.key())].added += it->added - it->matched;
    }
    return functions;
}

}  // namespace

QList<QList<ReviewHint>> lostTestHints(QList<TestChanges> files) {
    if (std::all_of(files.cbegin(), files.cend(), [](const TestChanges& file) { return file.lost.isEmpty(); })) {
        return QList<QList<ReviewHint>>(files.size());
    }
    auto functions = unmatchedFunctions(files);
    matchNames(files, functions, functionName);
    QList<QList<ReviewHint>> result;
    result.reserve(files.size());
    for (const auto& file : std::as_const(files)) {
        auto& hints = result.emplaceBack();
        for (const auto& test : file.lost) {
            if (hints.size() >= kMaxLostTests) {
                break;
            }
            const QString format = test.insideFunction ? tr("Test %1 is inside another function. Check its indentation.")
                                                       : tr("The test %1 was removed or renamed.");
            hints.append({ReviewHint::Kind::RemovedTest, test.line, format.arg(test.name)});
        }
    }
    return result;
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
