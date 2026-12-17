#include "core/FuzzyMatch.h"

#include <QRegularExpression>

#include <algorithm>
#include <vector>

namespace je {

namespace {

constexpr int kBaseScore = 1;
constexpr int kWordStartBonus = 8;
constexpr int kConsecutiveBonus = 5;
constexpr int kFileNameBonus = 1000;

bool isSeparator(QChar ch) {
    return ch == u'/' || ch == u'\\' || ch == u'_' || ch == u'-' || ch == u'.' || ch == u' ';
}

bool isWordStart(QStringView text, qsizetype index) {
    if (index == 0) {
        return true;
    }
    const QChar previous = text[index - 1];
    const QChar current = text[index];
    // 分隔符號之後或駝峰的大寫字母都算字首
    // After a separator, or the capital of a camel hump, counts as a word start.
    return isSeparator(previous) || (previous.isLower() && current.isUpper());
}

qsizetype fileNameStart(QStringView path) {
    for (qsizetype i = path.size() - 1; i >= 0; --i) {
        if (path[i] == u'/' || path[i] == u'\\') {
            return i + 1;
        }
    }
    return 0;
}

}  // namespace

FileQuery parseFileQuery(const QString& text) {
    QString pattern = text.trimmed();
    pattern.replace(u'\\', u'/');
    if (pattern.startsWith(QStringLiteral("./"))) {
        pattern.remove(0, 2);
    }
    static const QRegularExpression suffix(QStringLiteral(R"(^((?:[A-Za-z]:/)?[^:]+):([0-9]+)(?::([0-9]+))?$)"));
    const auto match = suffix.match(pattern);
    if (match.hasMatch()) {
        const int line = match.capturedView(2).toInt();
        const int column = match.hasCaptured(3) ? match.capturedView(3).toInt() : 1;
        if (line > 0 && column > 0) {
            return {match.captured(1), LspPosition{line - 1, column - 1}};
        }
    }
    return {pattern, std::nullopt};
}

int fuzzyScore(QStringView pattern, QStringView candidate) {
    int score = 0;
    qsizetype position = 0;
    qsizetype previousMatch = -2;
    for (const QChar wanted : pattern) {
        if (wanted == u' ') {
            continue;
        }
        const QChar lowered = wanted.toLower();
        while (position < candidate.size() && candidate[position].toLower() != lowered) {
            ++position;
        }
        if (position >= candidate.size()) {
            return -1;
        }
        score += kBaseScore;
        if (isWordStart(candidate, position)) {
            score += kWordStartBonus;
        }
        if (previousMatch == position - 1) {
            score += kConsecutiveBonus;
        }
        previousMatch = position;
        ++position;
    }
    return score;
}

QList<int> fuzzyRank(const QString& pattern, const QStringList& candidates, int limit) {
    QList<int> result;
    if (pattern.trimmed().isEmpty()) {
        const int count = std::min<int>(limit, static_cast<int>(candidates.size()));
        result.reserve(count);
        for (int i = 0; i < count; ++i) {
            result.append(i);
        }
        return result;
    }
    struct Scored {
        int index;
        int score;
    };
    std::vector<Scored> scored;
    for (int i = 0; i < candidates.size(); ++i) {
        const QStringView candidate(candidates[i]);
        const int nameScore = fuzzyScore(pattern, candidate.mid(fileNameStart(candidate)));
        const int score = nameScore >= 0 ? nameScore + kFileNameBonus : fuzzyScore(pattern, candidate);
        if (score >= 0) {
            scored.push_back({i, score});
        }
    }
    std::stable_sort(scored.begin(), scored.end(), [&candidates](const Scored& left, const Scored& right) {
        if (left.score != right.score) {
            return left.score > right.score;
        }
        return candidates[left.index].size() < candidates[right.index].size();
    });
    const auto count = std::min<std::size_t>(scored.size(), static_cast<std::size_t>(std::max(limit, 0)));
    result.reserve(static_cast<qsizetype>(count));
    for (std::size_t i = 0; i < count; ++i) {
        result.append(scored[i].index);
    }
    return result;
}

}  // namespace je
