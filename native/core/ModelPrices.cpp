#include "core/ModelPrices.h"

#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cmath>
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
QString plainName(const QString& model) {
    static const QRegularExpression prefix(QStringLiteral(R"(^(.*/|([a-z]+\.)?anthropic\.))"));
    static const QRegularExpression suffix(QStringLiteral(R"(([-@]\d{8}|-\d{4}-\d{2}-\d{2})?(-v\d+(:\d+)?)?(\[[^\]]*\])?$)"));
    QString name = model.toLower().remove(prefix).remove(suffix);
    // 有的代理寫成 claude-sonnet-4.5 / Some agents write claude-sonnet-4.5.
    return name.startsWith(u"claude-") ? name.replace(u'.', u'-') : name;
}

struct Rates {
    double input;
    double cacheRead;
    double cacheWrite;
    double output;
};

// 門檻只在超過時生效，0 是一般價格 / A threshold applies only above it. Zero is the base rate.
using Schedule = QMap<qint64, Rates>;

void addLongPrompt(Schedule& schedule, const LongPrompt& more) {
    if (more.above > 0) {
        const Rates base = schedule.first();
        schedule.insert(more.above, {base.input * more.input, base.cacheRead * more.input, base.cacheWrite * more.input, base.output * more.output});
    }
}

std::optional<Rates> readRates(const QJsonObject& cost, const Price* fallback) {
    constexpr double kMaxPrice = 100'000;
    const auto rate = [&cost](const char* key, double missing = -1.0) {
        const QJsonValue value = cost.value(QLatin1StringView(key));
        return value.isUndefined() ? missing : value.toDouble(-1.0);
    };
    const double input = rate("input");
    Rates rates{input, rate("cache_read", fallback ? fallback->cacheRead : input), rate("cache_write", input * kCacheWriteFactor), rate("output")};
    for (const double value : {rates.input, rates.cacheRead, rates.cacheWrite, rates.output}) {
        if (!std::isfinite(value) || value < 0 || value > kMaxPrice) {
            return std::nullopt;
        }
    }
    return rates;
}

Schedule readSchedule(const QJsonObject& cost, const Price* fallback) {
    const auto base = readRates(cost, fallback);
    if (!base || (cost.contains("tiers") && !cost.value("tiers").isArray())) {
        return {};
    }
    Schedule schedule{{0, *base}};
    for (const QJsonValue& value : cost.value("tiers").toArray()) {
        const QJsonObject tier = value.toObject().value("tier").toObject();
        const qint64 above = tier.value("size").toInteger();
        const auto rates = readRates(value.toObject(), nullptr);
        if (tier.value("type").toString() != u"context" || above <= 0 || schedule.contains(above) || !rates) {
            return {};
        }
        schedule.insert(above, *rates);
    }
    if (schedule.size() == 1 && fallback) {
        addLongPrompt(schedule, fallback->longPrompt);
    }
    return schedule;
}

QJsonObject costJson(const Schedule& schedule) {
    const auto json = [](const Rates& rates) {
        return QJsonObject{{"input", rates.input}, {"output", rates.output}, {"cache_read", rates.cacheRead}, {"cache_write", rates.cacheWrite}};
    };
    QJsonObject cost = json(schedule.first());
    QJsonArray tiers;
    for (auto it = std::next(schedule.cbegin()); it != schedule.cend(); ++it) {
        QJsonObject next = json(it.value());
        next.insert("tier", QJsonObject{{"type", "context"}, {"size", it.key()}});
        tiers.append(next);
    }
    if (!tiers.isEmpty()) {
        cost.insert("tiers", tiers);
    }
    return cost;
}

struct Provider {
    QStringView id;
    QStringView family;
};

constexpr Provider kProviders[] = {
    {u"openai", u"gpt-"}, {u"anthropic", u"claude-"}, {u"google", u"gemini-"}, {u"xai", u"grok-"},
    {u"moonshotai", u"kimi-"}, {u"alibaba", u"qwen"}, {u"zai", u"glm-"}, {u"deepseek", u"deepseek-"},
    {u"minimax", u"minimax-"}, {u"mistral", u"mistral-"},
};

bool accepts(const Provider& provider, const QString& id, const QJsonObject& model) {
    static const QRegularExpression validId(QStringLiteral(R"(^[a-z0-9][a-z0-9._-]{1,127}\z)"));
    if (!id.startsWith(provider.family) || !validId.match(id).hasMatch() || model.value("id").toString(id).toLower() != id) {
        return false;
    }
    const QJsonObject modes = model.value("modalities").toObject();
    return !model.contains("modalities") || (modes.value("input").toArray().contains("text") && modes.value("output").toArray().contains("text"));
}

}  // namespace

struct ModelPrices::Data {
    struct Entry {
        Schedule schedule;
        QByteArray fingerprint;
        const Price* bundled = nullptr;
    };
    QHash<QString, Entry> models;
    QByteArray json;

    QJsonObject add(const QString& name, const Schedule& schedule, const Price* bundled = nullptr) {
        const QJsonObject cost = costJson(schedule);
        const QByteArray digest = QCryptographicHash::hash(QJsonDocument(cost).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
        models.insert(name, {schedule, digest, bundled});
        return cost;
    }
};

ModelPrices::ModelPrices() {
    static const std::shared_ptr<const Data> bundled = [] {
        auto data = std::make_shared<Data>();
        for (const Price& price : kPrices) {
            Schedule schedule;
            schedule.insert(0, {price.input, price.cacheRead, price.input * kCacheWriteFactor, price.output});
            addLongPrompt(schedule, price.longPrompt);
            data->add(QString::fromLatin1(price.model.data(), static_cast<qsizetype>(price.model.size())), schedule, &price);
        }
        return data;
    }();
    data_ = bundled;
}

std::optional<ModelPrices> ModelPrices::fromModelsDev(const QByteArray& json) {
    const QJsonObject source = QJsonDocument::fromJson(json).object();
    ModelPrices result;
    auto data = std::make_shared<Data>(*result.data_);
    QJsonObject catalog;
    for (const Provider& provider : kProviders) {
        const QJsonObject models = source.value(provider.id).toObject().value("models").toObject();
        QJsonObject selected;
        for (auto it = models.constBegin(); it != models.constEnd(); ++it) {
            const QString id = it.key().toLower();
            const QJsonObject model = it.value().toObject();
            if (!accepts(provider, id, model)) {
                continue;
            }
            const QString name = plainName(id);
            if (name != id && selected.contains(name)) {
                continue;
            }
            const Schedule schedule = readSchedule(model.value("cost").toObject(), result.data_->models.value(name).bundled);
            if (!schedule.isEmpty()) {
                selected.insert(name, QJsonObject{{"cost", data->add(name, schedule)}});
            }
        }
        if (!selected.isEmpty()) {
            catalog.insert(provider.id.toString(), QJsonObject{{"models", selected}});
        }
    }
    if (!catalog.contains("openai") || !catalog.contains("anthropic") || !catalog.contains("google")) {
        return std::nullopt;
    }
    data->json = QJsonDocument(catalog).toJson(QJsonDocument::Compact);
    result.data_ = std::move(data);
    return result;
}

QByteArray ModelPrices::toJson() const {
    return data_->json;
}

QByteArray ModelPrices::fingerprint(const QString& model) const {
    const auto it = data_->models.constFind(plainName(model));
    return it == data_->models.cend() ? QByteArray("unknown") : it->fingerprint;
}

std::optional<double> ModelPrices::costOf(const QString& model, const RequestTokens& tokens) const {
    const auto found = data_->models.constFind(plainName(model));
    if (found == data_->models.cend()) {
        return std::nullopt;
    }
    const Schedule& schedule = found->schedule;
    auto it = schedule.lowerBound(tokens.prompt());
    const Rates& rates = it == schedule.cbegin() ? it.value() : std::prev(it).value();
    const double prompt = rates.input * (static_cast<double>(tokens.input) + kLongCacheWriteFactor * static_cast<double>(tokens.longCacheWrite))
                          + rates.cacheWrite * static_cast<double>(tokens.cacheWrite) + rates.cacheRead * static_cast<double>(tokens.cacheRead);
    const double cost = (prompt + rates.output * static_cast<double>(tokens.output)) / kTokensPerPrice;
    return cost * (tokens.fast ? kFastFactor : 1) * (tokens.usOnly ? kUsOnlyFactor : 1) + kSearchPrice * static_cast<double>(tokens.searches);
}

QDate pricesAsOf() {
    return {2026, 12, 25};
}

std::optional<double> costOf(const QString& model, const RequestTokens& tokens) {
    return ModelPrices{}.costOf(model, tokens);
}

}  // namespace je
