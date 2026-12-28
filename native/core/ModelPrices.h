#pragma once

#include <QByteArray>
#include <QDate>
#include <QString>

#include <memory>
#include <optional>

namespace je {

/// 一次請求用掉的 token。input 不含快取的部分 / The tokens of one request. The input leaves out what came from the cache.
struct RequestTokens {
    qint64 input = 0;
    qint64 cacheWrite = 0;
    /// 保留一小時的快取，寫入比較貴 / Cache kept for an hour, which costs more to write.
    qint64 longCacheWrite = 0;
    qint64 cacheRead = 0;
    qint64 output = 0;
    qint64 searches = 0;
    bool fast = false;
    bool usOnly = false;

    qint64 prompt() const { return input + cacheWrite + longCacheWrite + cacheRead; }
    qint64 total() const { return prompt() + output; }
};

class ModelPrices {
public:
    ModelPrices();
    static std::optional<ModelPrices> fromModelsDev(const QByteArray& json);
    QByteArray toJson() const;
    QByteArray fingerprint(const QString& model) const;
    std::optional<double> costOf(const QString& model, const RequestTokens& tokens) const;

private:
    struct Data;
    std::shared_ptr<const Data> data_;
};

/// 這次請求依 API 定價是多少美元；不認得的模型沒有答案，不拿相近的來猜。
/// What this request costs in US dollars at the API's list price. An unknown model has no answer rather than a guess.
std::optional<double> costOf(const QString& model, const RequestTokens& tokens);

/// 價目表抄錄的日期，畫面上要一起顯示 / The day the prices were copied, which is shown with every estimate.
QDate pricesAsOf();

}  // namespace je
