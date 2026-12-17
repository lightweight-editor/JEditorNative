#include "core/JsonPathInternal.h"

#include <QCoreApplication>

#include <algorithm>
#include <limits>
#include <utility>

namespace je::jsonpath {
namespace {

// 驗證只使用深度受限的堆疊。查詢還需保留位置，另限制文件與節點數。
// Validation needs only the bounded stack. Queries also retain offsets, so limit document and node counts.
constexpr int kMaxDepth = 128;
constexpr int kMaxNodes = 200000;
constexpr int kMaxQueryText = 4 * 1024 * 1024;
constexpr int kHexDigits = 4;
constexpr int kMaxOutlineRows = 4096;
constexpr int kMaxOutlineName = 256;
constexpr int kMaxOutlineUnits = 256 * 1024;

QString tr(const char* message) {
    return QCoreApplication::translate("JsonPath", message);
}

bool consume(QStringView text, int& cursor, QChar expected) {
    if (cursor == text.size() || text[cursor] != expected) {
        return false;
    }
    ++cursor;
    return true;
}

bool hexUnit(QStringView text, int& cursor, QChar& result) {
    ushort unit = 0;
    for (int digit = 0; digit < kHexDigits; ++digit) {
        if (cursor == text.size()) {
            return false;
        }
        const QChar ch = text[cursor];
        int value = 0;
        if (ch >= u'0' && ch <= u'9') {
            value = ch.unicode() - u'0';
        } else if (ch >= u'a' && ch <= u'f') {
            value = ch.unicode() - u'a' + 10;
        } else if (ch >= u'A' && ch <= u'F') {
            value = ch.unicode() - u'A' + 10;
        } else {
            return false;
        }
        unit = static_cast<ushort>(unit * 16 + value);
        ++cursor;
    }
    result = QChar(unit);
    return true;
}

bool readUnit(QStringView text, int& cursor, QChar quote, QChar& result) {
    if (cursor == text.size() || text[cursor] < u' ' || text[cursor] == quote) {
        return false;
    }
    result = text[cursor++];
    if (result != u'\\') {
        return true;
    }
    if (cursor == text.size()) {
        return false;
    }
    result = text[cursor++];
    if (result == quote || result == u'\\' || result == u'/') {
        return true;
    }
    if (result == u'u') {
        return hexUnit(text, cursor, result);
    }
    constexpr QStringView escapes(u"bfnrt");
    constexpr QStringView characters(u"\b\f\n\r\t");
    const auto index = escapes.indexOf(result);
    if (index < 0) {
        --cursor;
        return false;
    }
    result = characters[index];
    return true;
}

bool digits(QStringView text, int& cursor, const std::atomic_bool& cancelled) {
    const auto start = cursor;
    while (cursor < text.size() && text[cursor] >= u'0' && text[cursor] <= u'9') {
        if (cancelled.load(std::memory_order_relaxed)) {
            return false;
        }
        ++cursor;
    }
    return start != cursor;
}

}  // namespace

bool readString(QStringView text, int& cursor, QString* decoded, const std::atomic_bool& cancelled, int limit) {
    if (cursor == text.size() || (text[cursor] != u'"' && text[cursor] != u'\'')) {
        return false;
    }
    const QChar quote = text[cursor++];
    while (cursor < text.size() && !cancelled.load(std::memory_order_relaxed)) {
        if (consume(text, cursor, quote)) {
            return true;
        }
        QChar first;
        if (!readUnit(text, cursor, quote, first) || first.isLowSurrogate()) {
            return false;
        }
        if (decoded && (limit < 0 || decoded->size() < limit)) {
            *decoded += first;
        }
        if (first.isHighSurrogate()) {
            QChar second;
            if (!readUnit(text, cursor, quote, second) || !second.isLowSurrogate()) {
                return false;
            }
            if (decoded && (limit < 0 || decoded->size() < limit)) {
                *decoded += second;
            }
        }
    }
    return false;
}

bool readNumber(QStringView text, int& cursor, const std::atomic_bool& cancelled) {
    consume(text, cursor, u'-');
    if (!consume(text, cursor, u'0') && !digits(text, cursor, cancelled)) {
        return false;
    }
    if (consume(text, cursor, u'.') && !digits(text, cursor, cancelled)) {
        return false;
    }
    if (consume(text, cursor, u'E') || consume(text, cursor, u'e')) {
        if (!consume(text, cursor, u'-')) {
            consume(text, cursor, u'+');
        }
        return digits(text, cursor, cancelled);
    }
    return true;
}

namespace {

class Reader {
public:
    Reader(QStringView text, bool comments, QList<Node>* nodes, JsonPathError& error, const std::atomic_bool& cancelled,
           JsonOutline* outline = nullptr)
        : text_(text), comments_(comments), nodes_(nodes), error_(error), cancelled_(cancelled), outline_(outline) {}

    bool parse() {
        if (text_.size() >= std::numeric_limits<int>::max() || (nodes_ && text_.size() > kMaxQueryText)) {
            return fail(tr("The document is too large for JSONPath."));
        }
        if (!skipSpace() || !value({}, 0) || !skipSpace()) {
            return false;
        }
        return cursor_ == text_.size() || fail(tr("Unexpected text after the JSON value."));
    }

private:
    QChar peek() const { return cursor_ == text_.size() ? QChar() : text_[cursor_]; }
    bool take(QChar ch) { return consume(text_, cursor_, ch); }

    bool fail(const QString& message) {
        if (!cancelled_.load()) {
            const int column = cursor_ - lineStart_ + 1;
            error_ = {JsonPathError::Source::Document, cursor_, line_, column,
                      tr("JSON at line %1, column %2 — %3").arg(line_).arg(column).arg(message)};
        }
        return false;
    }

    void advance() {
        const QChar ch = text_[cursor_++];
        if (ch == u'\r' || ch == u'\n') {
            if (ch == u'\r') {
                take(u'\n');
            }
            ++line_;
            lineStart_ = cursor_;
        }
    }

    bool comment() {
        if (!comments_) {
            return fail(tr("Comments require JSONC."));
        }
        ++cursor_;
        const bool single = take(u'/');
        if (!single && !take(u'*')) {
            return fail(tr("Invalid JSONC comment."));
        }
        while (cursor_ < text_.size() && !cancelled_.load(std::memory_order_relaxed)) {
            if (single && (peek() == u'\n' || peek() == u'\r')) {
                return true;
            }
            if (!single && text_.sliced(cursor_).startsWith(u"*/")) {
                cursor_ += 2;
                return true;
            }
            advance();
        }
        return single || fail(tr("Unterminated JSONC comment."));
    }

    bool skipSpace() {
        while (cursor_ < text_.size() && !cancelled_.load(std::memory_order_relaxed)) {
            const QChar ch = peek();
            if (ch == u'/') {
                if (!comment()) {
                    return false;
                }
            } else if (ch == u' ' || ch == u'\t' || ch == u'\r' || ch == u'\n') {
                advance();
            } else {
                break;
            }
        }
        return !cancelled_.load(std::memory_order_relaxed);
    }

    bool key(QString& name) {
        const int start = cursor_ + 1;
        const bool capture = outline_ && outline_->keys.size() < kMaxOutlineRows && outlineBudget_ > 0;
        const int limit = std::min(kMaxOutlineName, outlineBudget_);
        QString* decoded = nodes_ || capture ? &name : nullptr;
        if (peek() != u'"' || !readString(text_, cursor_, decoded, cancelled_, capture ? limit + 1 : -1)) {
            return fail(tr("Expected a valid double-quoted object key."));
        }
        if (capture) {
            // 名稱最多多解一個字元來辨別是否截短。導覽範圍始終沿用原始碼的長度。
            // Decode at most one extra unit to detect clipping. Navigation always spans the full source key.
            if (name.size() > limit) {
                name.truncate(limit - 1);
                if (!name.isEmpty() && name.back().isHighSurrogate()) {
                    name.chop(1);
                }
                name += u'…';
            }
            outlineBudget_ -= static_cast<int>(name.size());
            outline_->keys.append({std::move(name), line_ - 1, start - lineStart_, cursor_ - start - 1});
        }
        if (!skipSpace()) {
            return false;
        }
        if (!take(u':')) {
            return fail(tr("Expected a colon after the key."));
        }
        return skipSpace();
    }

    bool container(Node& node, int parent, int depth) {
        const bool object = peek() == u'{';
        node.type = object ? JsonPathType::Object : JsonPathType::Array;
        ++cursor_;
        const QChar close = object ? u'}' : u']';
        if (!skipSpace()) {
            return false;
        }
        if (take(close)) {
            return true;
        }
        for (int index = 0;; ++index) {
            Node child;
            child.parent = parent;
            child.previous = node.last;
            child.ordinal = index;
            if (object && !key(child.key)) {
                return false;
            }
            node.last = nodes_ ? static_cast<int>(nodes_->size()) : -1;
            if (!value(std::move(child), depth + 1) || !skipSpace()) {
                return false;
            }
            if (take(close)) {
                return true;
            }
            if (!take(u',')) {
                return fail(tr("Expected a comma or a closing bracket."));
            }
            if (!skipSpace()) {
                return false;
            }
            if (peek() == close) {
                return (comments_ && take(close)) || fail(tr("Trailing commas require JSONC."));
            }
        }
    }

    bool literal(Node& node) {
        if (peek() == u'"') {
            node.type = JsonPathType::String;
            return readString(text_, cursor_, nullptr, cancelled_) || fail(tr("Invalid or unterminated JSON string."));
        }
        if (peek() == u'-' || (peek() >= u'0' && peek() <= u'9')) {
            node.type = JsonPathType::Number;
            return readNumber(text_, cursor_, cancelled_) || fail(tr("Invalid JSON number."));
        }
        const auto rest = text_.sliced(cursor_);
        for (const auto name : {QStringView(u"true"), QStringView(u"false"), QStringView(u"null")}) {
            if (rest.startsWith(name)) {
                node.type = name == u"null" ? JsonPathType::Null : JsonPathType::Boolean;
                cursor_ += static_cast<int>(name.size());
                return true;
            }
        }
        return fail(tr("Expected a JSON value."));
    }

    bool value(Node node, int depth) {
        if (depth > kMaxDepth) {
            return fail(tr("JSON nesting exceeds %1 levels.").arg(kMaxDepth));
        }
        if (nodes_ && nodes_->size() >= kMaxNodes) {
            return fail(tr("JSONPath can index at most %1 values.").arg(kMaxNodes));
        }
        node.start = cursor_;
        node.line = line_;
        const int index = nodes_ ? static_cast<int>(nodes_->size()) : -1;
        if (nodes_) {
            nodes_->append(Node{});
        }
        const bool group = peek() == u'{' || peek() == u'[';
        if (!(group ? container(node, index, depth) : literal(node))) {
            return false;
        }
        if (group && outline_ && line_ > node.line && outline_->folds.size() < kMaxOutlineRows) {
            outline_->folds.append({node.line - 1, line_ - 1});
        }
        if (nodes_) {
            node.end = cursor_;
            node.after = static_cast<int>(nodes_->size());
            (*nodes_)[index] = std::move(node);
        }
        return true;
    }

    QStringView text_;
    bool comments_;
    QList<Node>* nodes_;
    JsonPathError& error_;
    const std::atomic_bool& cancelled_;
    JsonOutline* outline_;
    int outlineBudget_ = kMaxOutlineUnits;
    int cursor_ = 0;
    int line_ = 1;
    int lineStart_ = 0;
};

}  // namespace

bool parseDocument(QStringView text, bool comments, QList<Node>* nodes, JsonPathError& error, const std::atomic_bool& cancelled) {
    return Reader(text, comments, nodes, error, cancelled).parse();
}

}  // namespace je::jsonpath

namespace je {

JsonOutline jsonOutline(const QString& text, bool comments, const std::atomic_bool& cancelled) {
    JsonOutline result;
    const bool valid = jsonpath::Reader(text, comments, nullptr, result.error, cancelled, &result).parse();
    if (cancelled.load()) {
        result = {};
        result.cancelled = true;
    } else if (!valid) {
        result.keys.clear();
        result.folds.clear();
    }
    return result;
}

bool validateJsonDocument(const QString& text, bool comments, QString* error, const std::atomic_bool& cancelled) {
    JsonPathError failure;
    const bool valid = jsonpath::parseDocument(text, comments, nullptr, failure, cancelled);
    if (error) {
        *error = cancelled.load() ? QString() : failure.message;
    }
    return valid && !cancelled.load();
}

}  // namespace je
