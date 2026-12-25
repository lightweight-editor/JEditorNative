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
constexpr LongPrompt kGeminiProLong{200'000, 2, 1.5};
constexpr LongPrompt kGrokLong{200'000, 2, 2};

/// 每百萬 token 的美元 / US dollars per million tokens.
struct Price {
    std::string_view model;
    double input;
    double cacheRead;
    double output;
    LongPrompt longPrompt = kSamePrice;
};

// 抄自 platform.claude.com/docs/en/about-claude/pricing、developers.openai.com/api/docs/pricing 與 ai.google.dev/gemini-api/docs/pricing，
// 其他廠商的抄自 models.dev。限時優惠不算，用平常的價格
// Copied from the three vendors' price pages named above, and those of the other vendors from models.dev. pricesAsOf() has the day. Offers
// for a limited time are left out in favour of the usual price.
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
    Price{"gemini-helium", 1.50, 0.075, 7.50}, Price{"gemini-4-neon", 3, 0.15, 15},
    Price{"gemini-4-hydrogen", 1.50, 0.075, 7.50}, Price{"gemini-4-carbon", 4, 0.20, 20},
    Price{"gemini-4-argon", 4, 0.20, 20}, Price{"gemini-3.8-flash", 1.50, 0.15, 7.50},
    Price{"gemini-3.7-flash", 1.50, 0.15, 7.50}, Price{"gemini-3.6-flash", 1.50, 0.15, 7.50},
    Price{"gemini-3.5-flash", 1.50, 0.15, 7.50}, Price{"gemini-3.5-flash-lite", 0.30, 0.03, 2.50},
    Price{"gemini-3.1-pro-preview", 2, 0.20, 12, kGeminiProLong}, Price{"gemini-3.1-pro-preview-customtools", 2, 0.20, 12, kGeminiProLong},
    Price{"gemini-3.1-flash-lite", 0.25, 0.025, 1.50}, Price{"gemini-3-flash-preview", 0.50, 0.05, 3},
    Price{"gemini-2.5-pro", 1.50, 0.15, 7.50}, Price{"gemini-2.5-flash", 0.30, 0.03, 2.50},
    Price{"gemini-2.5-flash-lite", 0.10, 0.01, 0.40},
    Price{"grok-4.7", 2, 0.50, 6, kGrokLong}, Price{"grok-4.6", 2, 0.50, 6, kGrokLong},
    Price{"grok-4.5", 2, 0.30, 6, kGrokLong}, Price{"grok-4.3", 1.25, 0.20, 2.50, kGrokLong},
    Price{"kimi-k3.1-pro", 2, 0.20, 10}, Price{"kimi-k3", 3, 0.30, 15},
    Price{"kimi-k2.7-code", 0.95, 0.19, 4}, Price{"kimi-k2.6", 0.95, 0.16, 4},
    Price{"qwen4-max", 1.413, 0.071, 4.24}, Price{"qwen3.8-max", 2, 0.25, 6},
    Price{"qwen3.8-flash", 0.113, 0.014, 0.382}, Price{"glm-5.4", 1.40, 0.26, 4.40},
    Price{"glm-5.3", 1.40, 0.26, 4.40}, Price{"glm-5.2", 1.40, 0.26, 4.40},
    Price{"glm-5.1", 1.40, 0.26, 4.40}, Price{"glm-5.3-flash", 0.15, 0.03, 0.50},
    Price{"glm-5", 1, 0.20, 3.20}, Price{"glm-4.7", 0.60, 0.11, 2.20},
    Price{"deepseek-v4-pro", 0.66, 0.022, 1.98}, Price{"deepseek-v4-flash", 0.15, 0.003, 0.60},
    Price{"deepseek-flash", 0.15, 0.003, 0.60}, Price{"minimax-m4", 0.80, 0.05, 3.10},
    Price{"minimax-m3", 0.30, 0.06, 1.20}, Price{"minimax-m2.7", 0.30, 0.06, 1.20},
    Price{"mistral-large-4", 0.70, 0.07, 2.10}, Price{"mistral-medium", 1.50, 0.15, 7.50},
    Price{"mistral-5-flash", 0.21, 0.025, 0.60},
};

/// 去掉轉售商的前綴、日期與 [1m] 這類後綴；其他部分要完全相同，mini 才不會被當成大模型
/// Without a reseller's prefix, a date or a suffix such as [1m]. The rest must match exactly, so that a mini is never taken for the full model.
std::string plainName(const QString& model) {
    static const QRegularExpression prefix(QStringLiteral(R"(^(.*/|([a-z]+\.)?anthropic\.))"));
    static const QRegularExpression suffix(QStringLiteral(R"(([-@]\d{8}|-\d{4}-\d{2}-\d{2})?(-v\d+(:\d+)?)?(\[[^\]]*\])?$)"));
    QString name = model.toLower().remove(prefix).remove(suffix);
    // 有的代理寫成 claude-sonnet-4.5 / Some agents write claude-sonnet-4.5.
    return (name.startsWith(u"claude-") ? name.replace(u'.', u'-') : name).toStdString();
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
