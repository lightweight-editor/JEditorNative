#pragma once

#include "core/ModelPrices.h"

#include <QStringList>

namespace je {

inline constexpr char kUpdatePricesKey[] = "agents/updateApiPrices";

struct PriceSnapshot {
    ModelPrices prices;
    QDate updated;
};

bool priceUpdatesEnabled();
/// 只在工作執行緒讀檔或下載，離線時也有內建價目表。
/// Read files or download only on a worker. The built-in prices are available offline.
PriceSnapshot cachedPrices(const QString& configFolder);
PriceSnapshot updatePrices(const QString& configFolder, const QStringList& curlCommand = {});

}  // namespace je
