#include "core/ModelPrices.h"

#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <iterator>
#include <string_view>

namespace je {

namespace {

constexpr double kTokensPerPrice = 1'000'000.0;
constexpr double kCacheWriteFactor = 1.25;
constexpr double kLongCacheWriteFactor = 2.0;
constexpr double kFastFactor = 2.0;
constexpr double kUsOnlyFactor = 1.1;
constexpr double kSearchPrice = 0.01;

/// 提示超過這麼長時，整個請求改用較高的價格 / Beyond this prompt length the whole request costs more.
struct LongPrompt {
    qint64 above = 0;
    double input = 1;
    double output = 1;
};
constexpr LongPrompt kSamePrice;
constexpr LongPrompt kGptLong{272'000, 2, 1.5};
constexpr LongPrompt kHaikuLong{100'000, 5, 5};

/// 每百萬 token 的美元 / US dollars per million tokens.
struct Price {
    std::string_view model;
    double input;
    double cacheRead;
    double output;
    LongPrompt longPrompt = kSamePrice;
};

// 抄自 platform.claude.com/docs/en/about-claude/pricing 與 developers.openai.com/api/docs/pricing
// Copied from the two vendors' price pages named above. pricesAsOf() has the day.
constexpr std::array kPrices = {
    Price{"claude-fable-5-2", 8, 0.20, 40}, Price{"claude-mythos-5-2", 8, 0.20, 40},
    Price{"claude-fable-5-1", 10, 0.25, 50}, Price{"claude-mythos-5-1", 10, 0.25, 50},
    Price{"claude-fable-5", 10, 1, 50}, Price{"claude-mythos-5", 10, 1, 50},
    Price{"claude-opus-5-6", 4, 0.20, 20}, Price{"claude-opus-5-5", 4, 0.20, 20},
    Price{"claude-opus-5", 5, 0.50, 25}, Price{"claude-opus-4-8", 5, 0.50, 25},
    Price{"claude-opus-4-7", 5, 0.50, 25}, Price{"claude-opus-4-6", 5, 0.50, 25},
    Price{"claude-opus-4-5", 5, 0.50, 25}, Price{"claude-opus-4-1", 15, 1.50, 75},
    Price{"claude-sonnet-5-6", 2, 0.10, 10}, Price{"claude-sonnet-5-5", 2, 0.10, 10},
    Price{"claude-sonnet-5", 2, 0.20, 10}, Price{"claude-sonnet-4-6", 3, 0.30, 15},
    Price{"claude-sonnet-4-5", 3, 0.30, 15}, Price{"claude-haiku-5-5", 0.10, 0.01, 0.50, kHaikuLong},
    Price{"claude-haiku-4-5", 1, 0.10, 5},
    Price{"gpt-6.3-astra", 8, 0.40, 40, kGptLong}, Price{"gpt-6.2-astra", 8, 0.40, 40, kGptLong},
    Price{"gpt-6-astra", 10, 1, 50, kGptLong}, Price{"gpt-6.2-sol", 2, 0.10, 10, kGptLong},
    Price{"gpt-6.1-sol", 2, 0.10, 10, kGptLong}, Price{"gpt-6-sol", 2, 0.20, 10, kGptLong},
    Price{"gpt-6.1-terra", 1, 0.05, 5, kGptLong}, Price{"gpt-6-luna", 0.10, 0.01, 0.50, kGptLong},
    Price{"gpt-5.6-sol", 5, 0.50, 30, kGptLong}, Price{"gpt-5.6-terra", 2, 0.20, 12, kGptLong},
    Price{"gpt-5.6-luna", 0.20, 0.02, 1.20, kGptLong}, Price{"gpt-5.5", 5, 0.50, 30, kGptLong},
    Price{"gpt-5.4", 2.50, 0.25, 15, kGptLong}, Price{"gpt-5.4-mini", 0.75, 0.075, 4.50},
    Price{"gpt-5.4-nano", 0.20, 0.02, 1.25}, Price{"gpt-5.3-codex", 1.75, 0.175, 14},
    Price{"gpt-5.2", 1.75, 0.175, 14}, Price{"gpt-5.1", 1.25, 0.125, 10},
};

/// 去掉日期與 [1m] 這類後綴；其他部分要完全相同，mini 才不會被當成大模型
/// Without a date or a suffix such as [1m]. The rest must match exactly, so that a mini is never taken for the full model.
std::string plainName(const QString& model) {
    static const QRegularExpression suffix(QStringLiteral(R"((-\d{8}|-\d{4}-\d{2}-\d{2})?(\[[^\]]*\])?$)"));
    return QString(model).remove(suffix).toStdString();
}

}  // namespace

QDate pricesAsOf() {
    return {2026, 12, 25};
}

std::optional<double> costOf(const QString& model, const RequestTokens& tokens) {
    const std::string name = plainName(model);
    const auto price = std::find_if(kPrices.cbegin(), kPrices.cend(), [&name](const Price& each) { return each.model == name; });
    if (price == kPrices.cend()) {
        return std::nullopt;
    }
    const LongPrompt& more = price->longPrompt;
    const bool isLong = more.above > 0 && tokens.prompt() > more.above;
    const double prompt = price->input * (static_cast<double>(tokens.input) + kCacheWriteFactor * static_cast<double>(tokens.cacheWrite)
                                          + kLongCacheWriteFactor * static_cast<double>(tokens.longCacheWrite))
                          + price->cacheRead * static_cast<double>(tokens.cacheRead);
    double cost = (prompt * (isLong ? more.input : 1) + price->output * static_cast<double>(tokens.output) * (isLong ? more.output : 1)) / kTokensPerPrice;
    cost *= (tokens.fast ? kFastFactor : 1) * (tokens.usOnly ? kUsOnlyFactor : 1);
    return cost + kSearchPrice * static_cast<double>(tokens.searches);
}

}  // namespace je
