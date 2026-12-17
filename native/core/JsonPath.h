#pragma once

#include <QList>
#include <QString>

#include <atomic>

namespace je {

enum class JsonPathType { Object, Array, String, Number, Boolean, Null };

struct JsonPathError {
    enum class Source { Document, Expression };
    Source source = Source::Document;
    int offset = 0;
    int line = 1;
    int column = 1;
    QString message;
};

/// start 與 end 是原文的 UTF-16 半開區間，line 與錯誤欄號從 1 起算。
/// start and end are UTF-16 [start, end) offsets in the original source. Lines and error columns start at one.
struct JsonPathMatch {
    int start = 0;
    int end = 0;
    int line = 1;
    JsonPathType type = JsonPathType::Null;
    QString path;
    QString preview;
};

struct JsonPathResult {
    QList<JsonPathMatch> matches;
    JsonPathError error;
    bool cancelled = false;

    bool ok() const { return !cancelled && error.message.isEmpty(); }
};

/// 限量查詢。不完整、失敗或已取消的查詢不會回傳部分結果。
/// Evaluate within bounded memory and work. Errors and cancellation never return partial results.
JsonPathResult evaluateJsonPath(const QString& text, const QString& expression, bool comments, const std::atomic_bool& cancelled);

/// 給語言伺服器的精簡大綱。位置從 0 起算，鍵的位置及長度指原文的引號內部。
/// Compact server outline. Zero-based key coordinates cover the raw text inside the quotes.
struct JsonOutline {
    struct Key {
        QString name;
        int line = 0;
        int column = 0;
        int length = 0;
    };
    struct Fold {
        int startLine = 0;
        int endLine = 0;
    };
    QList<Key> keys;
    QList<Fold> folds;
    JsonPathError error;
    bool cancelled = false;
};

JsonOutline jsonOutline(const QString& text, bool comments, const std::atomic_bool& cancelled);

/// 驗證整份文件，不建索引。comments 同時允許 JSONC 註解與結尾逗號。取消時回傳 false 且清空錯誤。
/// Validate the entire document without an index. comments enables JSONC comments and trailing commas.
/// Cancellation returns false and clears the error.
bool validateJsonDocument(const QString& text, bool comments, QString* error, const std::atomic_bool& cancelled);

}  // namespace je
