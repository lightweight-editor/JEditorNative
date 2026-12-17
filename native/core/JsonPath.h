#pragma once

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

/// 驗證整份文件，不建索引。comments 同時允許 JSONC 註解與結尾逗號。取消時回傳 false 且清空錯誤。
/// Validate the entire document without an index. comments enables JSONC comments and trailing commas.
/// Cancellation returns false and clears the error.
bool validateJsonDocument(const QString& text, bool comments, QString* error, const std::atomic_bool& cancelled);

}  // namespace je
