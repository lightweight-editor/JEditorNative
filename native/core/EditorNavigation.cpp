#include "core/EditorNavigation.h"

#include "core/TextIndent.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr QStringView kOpening = u"([{";
constexpr QStringView kClosing = u")]}";
constexpr QStringView kJumpable = u")]}\"'`";
constexpr int kBracketScanLimit = 200000;

bool isWordChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == u'_';
}

QString relativeDirectory(const QString& root, const QString& path) {
    const QString relative = QDir(root).relativeFilePath(QFileInfo(path).absolutePath());
    return relative == QStringLiteral(".") || relative.startsWith(QStringLiteral("..")) ? QString() : relative;
}

void appendUnique(QStringList& list, const QString& path) {
    const QString clean = QDir::cleanPath(path);
    if (!list.contains(clean)) {
        list.append(clean);
    }
}

// 行尾去掉註解後的最後一個字元 / The last character of a line once its comment is removed.
QChar lastCodeChar(const QString& line, bool python) {
    QString code = line;
    if (python) {
        const qsizetype hash = code.indexOf(u'#');
        if (hash >= 0) {
            code.truncate(hash);
        }
    }
    code = code.trimmed();
    return code.isEmpty() ? QChar() : code.back();
}

}  // namespace

bool isTestFile(const QString& path) {
    const QString name = QFileInfo(path).completeBaseName();
    return name.startsWith(QStringLiteral("test_")) || name.endsWith(QStringLiteral("_test"));
}

QStringList testFileCandidates(const QString& root, const QString& path) {
    const QFileInfo info(path);
    const QString testName = QStringLiteral("test_") + info.completeBaseName() + u'.' + info.suffix();
    QStringList candidates;
    appendUnique(candidates, info.dir().filePath(testName));
    appendUnique(candidates, QDir(root).filePath(QStringLiteral("tests/") + testName));
    QString package = relativeDirectory(root, path);
    // src 版面：src 不是套件的一部分 / The src layout: src is not part of the package.
    if (package == QStringLiteral("src") || package.startsWith(QStringLiteral("src/"))) {
        package = package.mid(QStringLiteral("src").size()).remove(0, package.size() > 3 ? 1 : 0);
    }
    if (!package.isEmpty()) {
        appendUnique(candidates, QDir(root).filePath(QStringLiteral("tests/") + package + u'/' + testName));
    }
    appendUnique(candidates, QDir(root).filePath(QStringLiteral("test/") + testName));
    return candidates;
}

QStringList subjectFileCandidates(const QString& root, const QString& path) {
    const QFileInfo info(path);
    QString base = info.completeBaseName();
    if (base.startsWith(QStringLiteral("test_"))) {
        base = base.mid(QStringLiteral("test_").size());
    } else if (base.endsWith(QStringLiteral("_test"))) {
        base.chop(QStringLiteral("_test").size());
    }
    const QString name = base + u'.' + info.suffix();
    QStringList candidates;
    appendUnique(candidates, info.dir().filePath(name));
    QString package = relativeDirectory(root, path);
    for (const QString& testDir : {QStringLiteral("tests"), QStringLiteral("test")}) {
        if (package == testDir || package.startsWith(testDir + u'/')) {
            package = package.mid(testDir.size() + 1);
        }
    }
    const QString inPackage = package.isEmpty() ? name : package + u'/' + name;
    appendUnique(candidates, QDir(root).filePath(inPackage));
    appendUnique(candidates, QDir(root).filePath(QStringLiteral("src/") + inPackage));
    return candidates;
}

int matchingBracketPosition(const QString& text, int position) {
    // 游標位置來自另一份文件快照時可能超出範圍，索引前先擋下。
    // A caret from a stale snapshot can lie outside the text; reject it before indexing.
    if (position < 0 || position > text.size()) {
        return -1;
    }
    int at = -1;
    if (position < text.size() && (kOpening.contains(text[position]) || kClosing.contains(text[position]))) {
        at = position;
    } else if (position > 0 && (kOpening.contains(text[position - 1]) || kClosing.contains(text[position - 1]))) {
        at = position - 1;
    }
    if (at < 0) {
        return -1;
    }
    const QChar bracket = text[at];
    const bool forward = kOpening.contains(bracket);
    const QChar partner = forward ? kClosing[kOpening.indexOf(bracket)] : kOpening[kClosing.indexOf(bracket)];
    const int step = forward ? 1 : -1;
    int depth = 0;
    const int limit = forward ? std::min(static_cast<int>(text.size()), at + kBracketScanLimit) : std::max(-1, at - kBracketScanLimit);
    for (int i = at; i != limit; i += step) {
        if (text[i] == bracket) {
            ++depth;
        } else if (text[i] == partner && --depth == 0) {
            return i;
        }
    }
    return -1;
}

std::optional<std::pair<int, int>> enclosingBracketPair(const QString& text, int position) {
    // 往回找第一個沒配對到的左括號，再找它的右括號 / Walk back to the first unmatched opener, then find its partner.
    int depth = 0;
    const int stop = std::max(-1, position - kBracketScanLimit);
    for (int i = std::min(position, static_cast<int>(text.size())) - 1; i > stop; --i) {
        const QChar ch = text[i];
        if (kClosing.contains(ch)) {
            ++depth;
        } else if (kOpening.contains(ch)) {
            if (depth == 0) {
                const int close = matchingBracketPosition(text, i);
                if (close >= position) {
                    return std::make_pair(i, close);
                }
                return std::nullopt;
            }
            --depth;
        }
    }
    return std::nullopt;
}

std::pair<int, int> indentedBlockLines(const QStringList& lines, int line) {
    if (line < 0 || line >= lines.size()) {
        return {line, line};
    }
    const auto indentOf = [&lines](int index) { return leadingWhitespace(lines[index]).size(); };
    const auto blank = [&lines](int index) { return lines[index].trimmed().isEmpty(); };
    const qsizetype indent = indentOf(line);
    int first = line;
    while (first > 0 && (blank(first - 1) || indentOf(first - 1) >= indent)) {
        --first;
    }
    int last = line;
    while (last + 1 < lines.size() && (blank(last + 1) || indentOf(last + 1) >= indent)) {
        ++last;
    }
    while (last > line && blank(last)) {
        --last;
    }
    while (first < line && blank(first)) {
        ++first;
    }
    return {first, last};
}

QStringList wordExpansions(const QString& text, int position) {
    int start = std::min(position, static_cast<int>(text.size()));
    while (start > 0 && isWordChar(text[start - 1])) {
        --start;
    }
    const QString prefix = text.mid(start, position - start);
    if (prefix.isEmpty()) {
        return {};
    }
    struct Found {
        QString word;
        int distance;
        bool before;
    };
    QList<Found> found;
    static const QRegularExpression wordPattern(QStringLiteral("[\\p{L}\\p{N}_]+"));
    for (auto it = wordPattern.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const QString word = match.captured(0);
        if (match.capturedStart() == start || word.size() <= prefix.size() || !word.startsWith(prefix)) {
            continue;
        }
        const bool before = match.capturedStart() < start;
        found.append({word, static_cast<int>(std::abs(match.capturedStart() - start)), before});
    }
    std::stable_sort(found.begin(), found.end(), [](const Found& left, const Found& right) {
        if (left.before != right.before) {
            return left.before;
        }
        return left.distance < right.distance;
    });
    QStringList result;
    for (const Found& item : std::as_const(found)) {
        if (!result.contains(item.word)) {
            result.append(item.word);
        }
    }
    return result;
}

std::optional<Diagnostic> nextDiagnostic(const QList<Diagnostic>& diagnostics, const LspPosition& caret, bool forward) {
    for (const bool errorsOnly : {true, false}) {
        QList<Diagnostic> candidates;
        for (const Diagnostic& diagnostic : diagnostics) {
            if (!errorsOnly || diagnostic.severity == DiagnosticSeverity::Error) {
                candidates.append(diagnostic);
            }
        }
        if (candidates.isEmpty()) {
            continue;
        }
        const auto key = [](const LspPosition& position) { return std::make_pair(position.line, position.character); };
        std::sort(candidates.begin(), candidates.end(),
                  [&key](const Diagnostic& left, const Diagnostic& right) { return key(left.range.start) < key(right.range.start); });
        if (forward) {
            for (const Diagnostic& diagnostic : std::as_const(candidates)) {
                if (key(diagnostic.range.start) > key(caret)) {
                    return diagnostic;
                }
            }
            return candidates.first();
        }
        for (auto it = candidates.crbegin(); it != candidates.crend(); ++it) {
            if (key(it->range.start) < key(caret)) {
                return *it;
            }
        }
        return candidates.last();
    }
    return std::nullopt;
}

std::optional<int> adjacentLine(const QList<int>& lines, int line, int direction) {
    QList<int> sorted = lines;
    std::sort(sorted.begin(), sorted.end());
    if (direction > 0) {
        const auto it = std::upper_bound(sorted.cbegin(), sorted.cend(), line);
        return it != sorted.cend() ? std::optional<int>(*it) : std::nullopt;
    }
    const auto it = std::lower_bound(sorted.cbegin(), sorted.cend(), line);
    return it != sorted.cbegin() ? std::optional<int>(*(it - 1)) : std::nullopt;
}

QList<std::pair<QString, QString>> pathComponents(const QString& path) {
    QList<std::pair<QString, QString>> components;
    QString current = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    while (!current.isEmpty()) {
        const QFileInfo info(current);
        const QString name = info.fileName().isEmpty() ? current : info.fileName();
        components.append({name, current});
        const QString parent = info.absolutePath();
        if (parent == current || info.isRoot()) {
            break;
        }
        current = QDir::cleanPath(parent);
    }
    return components;
}

bool canJumpOutOfClosing(const QString& restOfLine) {
    if (restOfLine.isEmpty()) {
        return false;
    }
    return std::all_of(restOfLine.cbegin(), restOfLine.cend(), [](QChar ch) { return kJumpable.contains(ch); });
}

QStringList autoIndentLines(const QStringList& lines, int first, int last, int indentWidth, bool python) {
    QString before;
    for (int i = first - 1; i >= 0; --i) {
        if (!lines[i].trimmed().isEmpty()) {
            before = lines[i];
            break;
        }
    }
    QStringList result;
    for (int i = first; i <= last && i < lines.size(); ++i) {
        const QString trimmed = lines[i].trimmed();
        if (trimmed.isEmpty()) {
            result.append(QString());
            continue;
        }
        const int previous = static_cast<int>(leadingWhitespace(before).size());
        const QChar opener = lastCodeChar(before, python);
        const bool opens = (python && opener == u':') || kOpening.contains(opener);
        int target = previous + (opens ? indentWidth : 0);
        if (python) {
            // Python 的縮排有語意：保留這一行自己的層次，只取整到縮排單位並限制在合理範圍
            // Python indentation carries meaning: keep the line's own level, only rounded to whole
            // indent steps and kept within what the previous line allows.
            const int own = (static_cast<int>(leadingWhitespace(lines[i]).size()) + indentWidth / 2) / indentWidth * indentWidth;
            target = opens ? std::max(own, target) : std::min(own, previous);
        } else if (kClosing.contains(trimmed.front())) {
            // 右括號開頭的行回到上一層 / A line starting with a closing bracket goes back one level.
            target = std::max(0, target - indentWidth);
        }
        result.append(QString(target, u' ') + trimmed);
        before = result.last();
    }
    return result;
}

}  // namespace je
