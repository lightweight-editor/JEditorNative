#include "syntax/RuleHighlighter.h"

#include "core/LanguageRegistry.h"

#include <QHash>
#include <QJsonArray>
#include <QLoggingCategory>

#include <limits>

Q_LOGGING_CATEGORY(lcRules, "jeditor.rules")

namespace je {

namespace {

constexpr int kMaxRules = 512;
constexpr int kMaxPatternLength = 16384;
constexpr int kMaxEmptyMatches = 64;
constexpr qsizetype kNoMatch = std::numeric_limits<qsizetype>::max();

QRegularExpression compilePattern(const QString& source, QRegularExpression::PatternOptions options, QStringList* errors) {
    if (source.isEmpty() || source.size() > kMaxPatternLength) {
        return {};
    }
    const auto limits = QStringLiteral("(*LIMIT_MATCH=30000)(*LIMIT_DEPTH=256)(*LIMIT_HEAP=1024)");
    QRegularExpression pattern(limits + source, options | QRegularExpression::UseUnicodePropertiesOption);
    if (!pattern.isValid()) {
        if (errors != nullptr) {
            errors->append(QStringLiteral("%1: %2").arg(source, pattern.errorString()));
        }
        return {};
    }
    pattern.optimize();
    return pattern;
}

// 從 from 開始的第一個非空比對；空比對無法前進，所以往後挪一格再找
// The first non-empty match from `from`; an empty match cannot advance, so search again one step on.
QRegularExpressionMatch firstMatch(const QRegularExpression& pattern, const QString& text, qsizetype from) {
    QRegularExpressionMatch match = pattern.match(text, from);
    int remaining = kMaxEmptyMatches;
    while (match.hasMatch() && match.capturedLength() == 0 && match.capturedStart() < text.size() && --remaining > 0) {
        match = pattern.match(text, match.capturedStart() + 1);
    }
    if (match.hasMatch() && match.capturedLength() == 0) {
        return {};
    }
    return match;
}

}  // namespace

std::shared_ptr<const HighlightRules> HighlightRules::compile(const QJsonObject& highlight, QStringList* errors) {
    auto rules = std::make_shared<HighlightRules>();
    const auto total = highlight.value("regions").toArray().size() + highlight.value("rules").toArray().size()
                     + highlight.value("keywords").toObject().size();
    if (total > kMaxRules) {
        if (errors) {
            errors->append(QStringLiteral("too many highlighting rules"));
        }
        return rules;
    }
    rules->addRegions(highlight.value("regions").toArray(), errors);
    rules->addKeywords(highlight.value("keywords").toObject(), highlight.value("ignoreCase").toBool());
    rules->addRules(highlight.value("rules").toArray(), errors);
    return rules;
}

void HighlightRules::addKeywords(const QJsonObject& keywords, bool ignoreCase) {
    const auto options = ignoreCase ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::NoPatternOption;
    for (auto it = keywords.constBegin(); it != keywords.constEnd(); ++it) {
        QStringList words;
        for (const QJsonValue& word : it.value().toArray()) {
            if (!word.toString().isEmpty()) {
                words.append(QRegularExpression::escape(word.toString()));
            }
        }
        if (words.isEmpty()) {
            continue;
        }
        // 用環視代替 \b：PowerShell 的 -eq 這類以連字號開頭的字也能整字比對
        // Lookarounds instead of \b, so words starting with a hyphen (PowerShell's -eq) match whole.
        const QString source = QStringLiteral(R"((?<![\w-])(?:%1)(?![\w-]))").arg(words.join(u'|'));
        const auto pattern = compilePattern(source, options, nullptr);
        if (!pattern.pattern().isEmpty()) {
            rules_.push_back({pattern, styleForCapture(it.key()), {}});
        }
    }
}

void HighlightRules::addRules(const QJsonArray& rules, QStringList* errors) {
    for (const QJsonValue& value : rules) {
        const QJsonObject object = value.toObject();
        Rule rule;
        rule.pattern = compilePattern(object.value("match").toString(), QRegularExpression::NoPatternOption, errors);
        if (!rule.pattern.isValid() || rule.pattern.pattern().isEmpty()) {
            continue;
        }
        rule.style = styleForCapture(object.value("style").toString());
        const QJsonObject captures = object.value("captures").toObject();
        for (auto it = captures.constBegin(); it != captures.constEnd(); ++it) {
            rule.captures.append({it.key().toInt(), styleForCapture(it.value().toString())});
        }
        rules_.push_back(rule);
    }
}

void HighlightRules::addRegions(const QJsonArray& regions, QStringList* errors) {
    for (const QJsonValue& value : regions) {
        const QJsonObject object = value.toObject();
        Region region;
        region.begin = compilePattern(object.value("begin").toString(), QRegularExpression::NoPatternOption, errors);
        region.end = compilePattern(object.value("end").toString(), QRegularExpression::NoPatternOption, errors);
        region.style = styleForCapture(object.value("style").toString());
        if (region.begin.isValid() && region.end.isValid() && !region.begin.pattern().isEmpty() && !region.end.pattern().isEmpty()) {
            regions_.push_back(region);
        }
    }
}

void HighlightRules::emitRule(const Rule& rule, const QRegularExpressionMatch& match, const Sink& sink) const {
    if (rule.style != TokenStyle::None) {
        sink(static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedLength()), rule.style);
    }
    for (const auto& [group, style] : rule.captures) {
        if (match.capturedLength(group) > 0) {
            sink(static_cast<int>(match.capturedStart(group)), static_cast<int>(match.capturedLength(group)), style);
        }
    }
}

int HighlightRules::finishRegion(const QString& text, int regionIndex, int from, int start, const Sink& sink,
                                 int* next) const {
    // 從 from 找區域的結尾；找不到時整行剩下的都屬於區域，狀態延續到下一行
    // Look for the region's end from `from`; without one the rest of the line belongs to the region
    // and the state carries on to the next line.
    const Region& region = regions_[static_cast<std::size_t>(regionIndex)];
    const QRegularExpressionMatch end = firstMatch(region.end, text, from);
    const int length = static_cast<int>(text.size());
    if (!end.hasMatch()) {
        sink(start, length - start, region.style);
        *next = length;
        return regionIndex;
    }
    const int stop = static_cast<int>(end.capturedEnd());
    sink(start, stop - start, region.style);
    *next = stop;
    return -1;
}

int HighlightRules::highlightLine(const QString& text, int previousState, const Sink& sink,
                                  const std::function<bool()>& stopped) const {
    int position = 0;
    if (previousState >= 0 && previousState < static_cast<int>(regions_.size())) {
        if (finishRegion(text, previousState, 0, 0, sink, &position) >= 0) {
            return previousState;
        }
    }
    const std::size_t regionCount = regions_.size();
    const std::size_t total = regionCount + rules_.size();
    // 每個規則記住它下一個比對，只有被越過時才重找，一行裡每條規則大約只跑幾次
    // Each rule remembers its next match and searches again only once passed, so each rule runs only
    // a few times per line.
    std::vector<QRegularExpressionMatch> matches(total);
    std::vector<qsizetype> starts(total, -1);
    while (position < text.size() && (!stopped || !stopped())) {
        std::size_t best = total;
        qsizetype bestStart = kNoMatch;
        for (std::size_t i = 0; i < total; ++i) {
            if (starts[i] != kNoMatch && starts[i] < position) {
                const QRegularExpression& pattern = i < regionCount ? regions_[i].begin : rules_[i - regionCount].pattern;
                matches[i] = firstMatch(pattern, text, position);
                starts[i] = matches[i].hasMatch() ? matches[i].capturedStart() : kNoMatch;
            }
            if (starts[i] < bestStart) {
                best = i;
                bestStart = starts[i];
            }
        }
        if (best == total) {
            break;
        }
        if (best < regionCount) {
            const int state = finishRegion(text, static_cast<int>(best), static_cast<int>(matches[best].capturedEnd()),
                                           static_cast<int>(bestStart), sink, &position);
            if (state >= 0) {
                return state;
            }
            continue;
        }
        emitRule(rules_[best - regionCount], matches[best], sink);
        position = static_cast<int>(matches[best].capturedEnd());
    }
    return -1;
}

namespace {

QHash<QString, std::shared_ptr<const HighlightRules>>& ruleCache() {
    static QHash<QString, std::shared_ptr<const HighlightRules>> cache;
    return cache;
}

}  // namespace

std::shared_ptr<const HighlightRules> HighlightRules::forLanguage(const QString& languageId) {
    auto& cache = ruleCache();
    const auto it = cache.constFind(languageId);
    if (it != cache.cend()) {
        return *it;
    }
    std::shared_ptr<const HighlightRules> rules;
    const LanguageDefinition* language = LanguageRegistry::instance().byId(languageId);
    if (language != nullptr && !language->highlight.isEmpty()) {
        QStringList errors;
        rules = compile(language->highlight, &errors);
        for (const QString& error : errors) {
            qCWarning(lcRules, "%s: %s", qUtf8Printable(languageId), qUtf8Printable(error));
        }
        if (rules->isEmpty()) {
            rules.reset();
        }
    }
    cache.insert(languageId, rules);
    return rules;
}

void HighlightRules::clearCache() {
    ruleCache().clear();
}

}  // namespace je
