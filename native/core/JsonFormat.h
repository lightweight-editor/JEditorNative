#pragma once

#include <QString>

#include <atomic>
#include <optional>

namespace je {

struct JsonFormatOptions {
    int indentWidth = 4;
    bool tabs = false;
    bool comments = true;
};

/// 重新排版 JSON（也接受 JSONC 的註解與結尾逗號）：保留鍵的順序與註解，空物件與空陣列不展開。
/// QJsonDocument 會把鍵排序又丟掉註解，所以這裡逐字元掃描。
/// Reformat JSON (JSONC comments and trailing commas too), keeping key order and comments; empty
/// objects and arrays stay on one line. QJsonDocument sorts keys and drops comments, hence a
/// character-level scanner here.
std::optional<QString> formatJson(const QString& text, JsonFormatOptions options, QString* error = nullptr,
                                  const std::atomic_bool* cancel = nullptr);

}  // namespace je
