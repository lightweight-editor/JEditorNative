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
// 整段連續出現的字比散在各處的字首更像使用者要的；兩個字母相連常是巧合，所以從第三個起才加分
// Letters found in one piece beat the same letters scattered over word starts. Two in a row are often chance, so the
// bonus starts at the third.
constexpr int kRunBonus = 7;
constexpr int kChanceRun = 2;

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

// 要找的字整段出現的位置，優先選在字首的；沒有就是 -1 / Where the pattern occurs in one piece, preferring a word start; -1 when
// it does not.
qsizetype runStart(QStringView pattern, QStringView candidate) {
    const qsizetype first = candidate.indexOf(pattern, 0, Qt::CaseInsensitive);
    for (qsizetype at = first; at >= 0; at = candidate.indexOf(pattern, at + 1, Qt::CaseInsensitive)) {
        if (isWordStart(candidate, at)) {
            return at;
        }
    }
    return first;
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
    const QStringView word = pattern.trimmed();
    if (const qsizetype run = word.isEmpty() ? -1 : runStart(word, candidate); run >= 0) {
        const int letters = static_cast<int>(word.size());
        return letters * kBaseScore + (letters - 1) * kConsecutiveBonus + std::max(0, letters - kChanceRun) * kRunBonus
               + (isWordStart(candidate, run) ? kWordStartBonus : 0);
    }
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

QList<int> fuzzyPositions(QStringView pattern, QStringView candidate) {
    const QStringView wanted = pattern.trimmed();
    QList<int> positions;
    if (wanted.isEmpty()) {
        return positions;
    }
    if (const qsizetype run = runStart(wanted, candidate); run >= 0) {
        for (qsizetype i = 0; i < wanted.size(); ++i) {
            positions.append(static_cast<int>(run + i));
        }
        return positions;
    }
    qsizetype position = 0;
    for (const QChar letter : wanted) {
        if (letter == u' ') {
            continue;
        }
        const QChar lowered = letter.toLower();
        while (position < candidate.size() && candidate[position].toLower() != lowered) {
            ++position;
        }
        if (position >= candidate.size()) {
            return {};
        }
        positions.append(static_cast<int>(position++));
    }
    return positions;
}

QList<int> fuzzyRank(const QString& pattern, const QStringList& candidates, int limit) {
    return fuzzyRank(pattern, static_cast<int>(candidates.size()), [&candidates](int i) { return candidates.at(i); },
                     limit, nullptr);
}

QList<int> fuzzyRank(const QString& pattern, int size, const FuzzyKey& key, int limit, const std::atomic_bool* cancel) {
    if (limit <= 0 || size <= 0) {
        return {};
    }
    const bool empty = pattern.trimmed().isEmpty();
    QList<int> result;
    result.reserve(std::min(limit, size));
    struct Scored {
        int index;
        int score;
        qsizetype length;
    };
    const auto better = [](const Scored& a, const Scored& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return a.length == b.length ? a.index < b.index : a.length < b.length;
    };
    // 只保留會顯示的前幾筆，同分依原始順序排列。首筆是目前最弱的候選項。
    // Keep just the visible hits, breaking ties in input order. The weakest hit is at the front.
    std::vector<Scored> best;
    best.reserve(static_cast<std::size_t>(std::min(limit, size)));
    for (int i = 0; i < size; ++i) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            return {};
        }
        const auto text = key(i);
        if (!text) {
            continue;
        }
        if (empty) {
            result.append(i);
            if (result.size() == limit) {
                break;
            }
            continue;
        }
        const QStringView candidate(*text);
        const int nameScore = fuzzyScore(pattern, candidate.mid(fileNameStart(candidate)));
        const int score = nameScore >= 0 ? nameScore + kFileNameBonus : fuzzyScore(pattern, candidate);
        if (score < 0) {
            continue;
        }
        const Scored hit{i, score, candidate.size()};
        if (static_cast<int>(best.size()) == limit) {
            if (!better(hit, best.front())) {
                continue;
            }
            std::pop_heap(best.begin(), best.end(), better);
            best.pop_back();
        }
        best.push_back(hit);
        std::push_heap(best.begin(), best.end(), better);
    }
    std::sort_heap(best.begin(), best.end(), better);
    for (const auto& hit : best) {
        result.append(hit.index);
    }
    return result;
}

}  // namespace je
