#include "core/TodoScan.h"

#include <QSet>

#include <algorithm>

namespace je {

const QRegularExpression& todoPattern() {
    static const QRegularExpression pattern = todoPatternFor(defaultTodoWords(), false);
    return pattern;
}

QStringList defaultTodoWords() {
    return {QStringLiteral("TODO"), QStringLiteral("FIXME")};
}

QStringList cleanTodoWords(const QStringList& words, bool caseSensitive) {
    QStringList cleaned;
    QSet<QString> seen;
    for (const QString& word : words) {
        const QString trimmed = word.trimmed();
        const QString key = caseSensitive ? trimmed : trimmed.toCaseFolded();
        if (trimmed.isEmpty() || trimmed.size() > kMaxTodoWordLength || seen.contains(key)) {
            continue;
        }
        seen.insert(key);
        cleaned.append(trimmed);
        if (cleaned.size() >= kMaxTodoWords) {
            break;
        }
    }
    return cleaned.isEmpty() ? defaultTodoWords() : cleaned;
}

QRegularExpression todoPatternFor(const QStringList& words, bool caseSensitive) {
    QStringList alternatives;
    for (const QString& word : cleanTodoWords(words, caseSensitive)) {
        alternatives.append(QRegularExpression::escape(word));
    }
    // 長的先試，「TODO」與「TODO2」都有時不會只配到前段 / Longer words first, so TODO2 is not cut to TODO.
    std::stable_sort(alternatives.begin(), alternatives.end(),
                     [](const QString& left, const QString& right) { return left.size() > right.size(); });
    // 用前後看而不是 \b：字詞本身可以用符號開頭或結尾，例如 @todo
    // Lookarounds rather than \b, so a word may begin or end with a symbol such as @todo.
    const QString source = QStringLiteral("(?<!\\w)(?:%1)(?!\\w)").arg(alternatives.join(u'|'));
    return QRegularExpression(source, caseSensitive ? QRegularExpression::NoPatternOption
                                                    : QRegularExpression::CaseInsensitiveOption);
}

qsizetype commentStart(QStringView line) {
    static const QStringList markers = {"#", "//", "/*", "<!--", "--", ";"};
    auto start = line.size();
    for (const QString& marker : markers) {
        const auto found = line.indexOf(marker);
        if (found >= 0) {
            start = std::min(start, found + marker.size());
        }
    }
    // 區塊註解的續行常以 * 開頭 / Continuation lines of block comments often start with *.
    if (line.trimmed().startsWith(u'*')) {
        start = std::min(start, line.indexOf(u'*') + 1);
    }
    return start;
}

bool isInComment(const QString& line, int column) {
    return column < line.size() && column >= commentStart(line);
}

}  // namespace je
