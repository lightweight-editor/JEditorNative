#include "syntax/TextMateData.h"

#include <QDeadlineTimer>

#include <algorithm>

namespace je {
namespace {

using textmate::Rule;

constexpr qsizetype kMaxScanUnits = 256 * 1024;
constexpr qsizetype kMaxLineUnits = 32 * 1024;
constexpr int kMaxRegionDepth = 64;
constexpr int kMaxSteps = 2000000;
constexpr int kMaxScanMs = 500;

TokenStyle inherited(TokenStyle style, TokenStyle parent) {
    return style == TokenStyle::None ? parent : style;
}

struct Search {
    qsizetype line = -1;
    QRegularExpressionMatch match;
};

struct Region {
    int index;
    TokenStyle delimiter;
    TokenStyle content;
    QRegularExpression end;
    Search search;
};

struct Next {
    int index = -1;
    bool closing = false;
    QRegularExpressionMatch match;
};

class Lexer final {
public:
    Lexer(const textmate::Program& program, const std::atomic_bool& token)
        : program_(program), cancel_(token), searches_(program.rules.size()) {}

    LexicalStyles scan(const QString& text) {
        if (cancel_.load() || text.size() > kMaxScanUnits) {
            return {};
        }
        styles_.resize(text.size(), TokenStyle::None);
        while (offset_ < text.size() && !stopped()) {
            const auto nextLine = text.indexOf(u'\n', offset_);
            const auto stop = nextLine < 0 ? text.size() : nextLine + 1;
            line_ = QStringView(text).mid(offset_, stop - offset_);
            if (line_.size() <= kMaxLineUnits) {
                scanLine();
            }
            offset_ = stop;
        }
        return cancel_.load() ? LexicalStyles{} : std::move(styles_);
    }

private:
    bool stopped() const {
        return remaining_ <= 0 || cancel_.load() || deadline_.hasExpired();
    }

    const QRegularExpressionMatch& search(const QRegularExpression& pattern, Search& cache) const {
        // 同一行已找過的候選結果在被消耗之前可以重用。
        // Reuse a candidate until a previous match has consumed its position.
        if (cache.line != offset_ || (cache.match.hasMatch() && cache.match.capturedStart() < from_)) {
            cache.line = offset_;
            cache.match = pattern.matchView(line_, from_);
        }
        return cache.match;
    }

    Next nextMatch() {
        Next next;
        const auto& group = program_.rules.at(stack_.isEmpty() ? 0 : stack_.last().index);
        if (!stack_.isEmpty()) {
            auto& region = stack_.last();
            const auto& match = search(region.end, region.search);
            if (match.hasMatch()) {
                next = {region.index, true, match};
            }
        }
        for (const int index : group.patterns) {
            if (--remaining_ <= 0 || ((remaining_ & 63) == 0 && stopped())) {
                break;
            }
            const auto& rule = program_.rules.at(index);
            const auto& hit = search(rule.start, searches_[index]);
            if (!hit.hasMatch() || hit.capturedLength() <= 0) {
                continue;
            }
            const auto start = hit.capturedStart();
            if (next.index < 0 || start < next.match.capturedStart()
                || (start == next.match.capturedStart() && next.closing && group.applyEndLast)) {
                next = {index, false, hit};
                if (start == from_) {
                    break;
                }
            }
        }
        return next;
    }

    void paint(qsizetype start, qsizetype end, TokenStyle style) {
        if (style != TokenStyle::None && start >= 0 && start < end && end <= line_.size()) {
            std::fill(styles_.begin() + offset_ + start, styles_.begin() + offset_ + end, style);
        }
    }

    void open(const Rule& rule, const Next& next, TokenStyle delimiter) {
        if (stack_.size() >= kMaxRegionDepth) {
            return;
        }
        const auto end = rule.endTemplate.isEmpty() ? rule.end
            : textmate::compilePattern(textmate::expandEnd(rule.endTemplate, next.match));
        if (!end.pattern().isEmpty()) {
            stack_.append({next.index, delimiter, inherited(rule.content, delimiter), end, {}});
        }
    }

    void scanLine() {
        from_ = 0;
        while (from_ <= line_.size() && !stopped()) {
            const auto base = stack_.isEmpty() ? TokenStyle::None : stack_.last().content;
            const auto next = nextMatch();
            if (next.index < 0) {
                paint(from_, line_.size(), base);
                return;
            }
            const auto& rule = program_.rules.at(next.index);
            const auto style = next.closing ? stack_.last().delimiter : inherited(rule.style, base);
            const auto start = next.match.capturedStart();
            const auto end = next.match.capturedEnd();
            paint(from_, start, base);
            paint(start, end, style);
            const auto& captures = next.closing ? rule.closeCaptures : rule.openCaptures;
            for (const auto& capture : captures) {
                paint(next.match.capturedStart(capture.group), next.match.capturedEnd(capture.group), capture.style);
            }
            // 只有關閉區域能匹配空字串，每步必定前進或退出一層。
            // Only a closing delimiter can be empty, so every step consumes text or pops a region.
            if (next.closing) {
                stack_.removeLast();
            } else if (rule.kind == Rule::Kind::Region) {
                open(rule, next, style);
            }
            from_ = end;
        }
    }

    const textmate::Program& program_;
    const std::atomic_bool& cancel_;
    QList<Search> searches_;
    QList<Region> stack_;
    QDeadlineTimer deadline_{kMaxScanMs};
    int remaining_ = kMaxSteps;
    LexicalStyles styles_;
    QStringView line_;
    qsizetype offset_ = 0;
    qsizetype from_ = 0;
};

}  // namespace

LexicalStyles TextMateGrammar::highlight(const QString& text, const std::atomic_bool& cancel) const {
    return Lexer(*program_, cancel).scan(text);
}

}  // namespace je
