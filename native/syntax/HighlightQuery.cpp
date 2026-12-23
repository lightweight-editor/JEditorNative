#include "syntax/HighlightQuery.h"

#include <tree_sitter/api.h>

#include <algorithm>
#include <array>
#include <utility>

namespace je {

namespace {

QString queryString(const TSQuery* query, std::uint32_t id) {
    std::uint32_t length = 0;
    const char* value = ts_query_string_value_for_id(query, id, &length);
    return QString::fromUtf8(value, static_cast<qsizetype>(length));
}

QString captureName(const TSQuery* query, std::uint32_t id) {
    std::uint32_t length = 0;
    const char* value = ts_query_capture_name_for_id(query, id, &length);
    return QString::fromUtf8(value, static_cast<qsizetype>(length));
}

// 位元組（UTF-16）位置轉成字元位置 / A UTF-16 byte offset as a character position.
int toChar(std::uint32_t byte) {
    return static_cast<int>(byte / 2);
}

QStringView nodeText(TSNode node, const QString& text) {
    const int start = toChar(ts_node_start_byte(node));
    const int end = toChar(ts_node_end_byte(node));
    if (start < 0 || end > text.size() || start > end) {
        return {};
    }
    return QStringView(text).mid(start, end - start);
}

// 背景上色時查詢游標同時追蹤的比對上限，病態的文法不會吃光記憶體
// The in-progress match limit for worker highlighting, so a pathological grammar cannot exhaust memory.
constexpr std::uint32_t kWorkerMatchLimit = 512;

struct OrderedSpan {
    HighlightSpan span;
    int nodeEnd = 0;
    std::uint32_t pattern = 0;
};

}  // namespace

TokenStyle styleForCapture(QStringView captureName) {
    static const std::array<std::pair<QStringView, TokenStyle>, 23> table = {{
        {u"keyword", TokenStyle::Keyword},
        {u"string.escape", TokenStyle::Escape},
        {u"escape", TokenStyle::Escape},
        {u"string", TokenStyle::String},
        {u"comment", TokenStyle::Comment},
        {u"number", TokenStyle::Number},
        {u"float", TokenStyle::Number},
        {u"function.builtin", TokenStyle::FunctionBuiltin},
        {u"function", TokenStyle::Function},
        {u"method", TokenStyle::Function},
        {u"decorator", TokenStyle::Decorator},
        {u"attribute", TokenStyle::Decorator},
        {u"constant.builtin", TokenStyle::ConstantBuiltin},
        {u"boolean", TokenStyle::ConstantBuiltin},
        {u"constant", TokenStyle::Constant},
        {u"constructor", TokenStyle::Type},
        {u"type", TokenStyle::Type},
        {u"property", TokenStyle::Property},
        {u"operator", TokenStyle::Operator},
        {u"variable.builtin", TokenStyle::VariableBuiltin},
        {u"variable.parameter", TokenStyle::Parameter},
        {u"variable", TokenStyle::Variable},
        {u"punctuation", TokenStyle::Punctuation},
    }};
    // 名稱完全相同或是「前綴.」開頭才算，取最長的那個
    // A name counts when equal to an entry or starting with "entry."; the longest entry wins.
    TokenStyle best = TokenStyle::None;
    qsizetype bestLength = 0;
    for (const auto& [prefix, style] : table) {
        const bool matches = captureName == prefix
                             || (captureName.startsWith(prefix) && captureName.size() > prefix.size()
                                 && captureName[prefix.size()] == u'.');
        if (matches && prefix.size() > bestLength) {
            best = style;
            bestLength = prefix.size();
        }
    }
    if (captureName == u"embedded") {
        return TokenStyle::Variable;
    }
    return best;
}

std::unique_ptr<HighlightQuery> HighlightQuery::create(const TSLanguage* language, const QByteArray& source,
                                                       QString* error) {
    std::uint32_t errorOffset = 0;
    TSQueryError errorType = TSQueryErrorNone;
    TSQuery* query = ts_query_new(language, source.constData(), static_cast<std::uint32_t>(source.size()),
                                  &errorOffset, &errorType);
    if (query == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("query error %1 at offset %2").arg(static_cast<int>(errorType)).arg(errorOffset);
        }
        return nullptr;
    }
    std::unique_ptr<HighlightQuery> result(new HighlightQuery(query));
    result->loadPredicates();
    return result;
}

HighlightQuery::HighlightQuery(TSQuery* query) : query_(query) {
    const std::uint32_t captureCount = ts_query_capture_count(query_);
    captureStyles_.reserve(captureCount);
    for (std::uint32_t i = 0; i < captureCount; ++i) {
        captureStyles_.push_back(styleForCapture(captureName(query_, i)));
    }
}

HighlightQuery::~HighlightQuery() {
    ts_query_delete(query_);
}

void HighlightQuery::loadPredicates() {
    const std::uint32_t patternCount = ts_query_pattern_count(query_);
    predicates_.resize(patternCount);
    for (std::uint32_t pattern = 0; pattern < patternCount; ++pattern) {
        std::uint32_t stepCount = 0;
        const TSQueryPredicateStep* steps = ts_query_predicates_for_pattern(query_, pattern, &stepCount);
        std::uint32_t index = 0;
        while (index < stepCount) {
            // 一個述詞：名稱、參數……、Done / One predicate: its name, its arguments, then Done.
            std::vector<TSQueryPredicateStep> parts;
            while (index < stepCount && steps[index].type != TSQueryPredicateStepTypeDone) {
                parts.push_back(steps[index]);
                ++index;
            }
            ++index;
            if (parts.size() < 2 || parts[0].type != TSQueryPredicateStepTypeString
                || parts[1].type != TSQueryPredicateStepTypeCapture) {
                continue;
            }
            const QString name = queryString(query_, parts[0].value_id);
            Predicate predicate;
            predicate.capture = parts[1].value_id;
            QStringList arguments;
            for (std::size_t i = 2; i < parts.size(); ++i) {
                if (parts[i].type == TSQueryPredicateStepTypeString) {
                    arguments.append(queryString(query_, parts[i].value_id));
                }
            }
            if ((name == "match?" || name == "not-match?") && !arguments.isEmpty()) {
                predicate.kind = name == "match?" ? Predicate::Kind::Match : Predicate::Kind::NotMatch;
                const auto limits = QStringLiteral("(*LIMIT_MATCH=30000)(*LIMIT_DEPTH=256)(*LIMIT_HEAP=1024)");
                predicate.regex = QRegularExpression(limits + arguments.first());
            } else if ((name == "eq?" || name == "not-eq?") && !arguments.isEmpty()) {
                predicate.kind = name == "eq?" ? Predicate::Kind::Eq : Predicate::Kind::NotEq;
                predicate.literal = arguments.first();
            } else if (name == "any-of?") {
                predicate.kind = Predicate::Kind::AnyOf;
                predicate.values = arguments;
            } else {
                // 不認得的述詞（例如 #set!）不影響上色 / Unknown predicates (#set!, say) do not affect colouring.
                continue;
            }
            predicates_[pattern].push_back(std::move(predicate));
        }
    }
}

bool HighlightQuery::predicatesHold(std::uint32_t pattern, const void* matchPointer, const QString& text) const {
    const auto* match = static_cast<const TSQueryMatch*>(matchPointer);
    for (const Predicate& predicate : predicates_[pattern]) {
        for (std::uint16_t i = 0; i < match->capture_count; ++i) {
            if (match->captures[i].index != predicate.capture) {
                continue;
            }
            const QStringView value = nodeText(match->captures[i].node, text);
            bool holds = true;
            switch (predicate.kind) {
                case Predicate::Kind::Match:
                    holds = predicate.regex.matchView(value).hasMatch();
                    break;
                case Predicate::Kind::NotMatch:
                    holds = !predicate.regex.matchView(value).hasMatch();
                    break;
                case Predicate::Kind::Eq:
                    holds = value == predicate.literal;
                    break;
                case Predicate::Kind::NotEq:
                    holds = value != predicate.literal;
                    break;
                case Predicate::Kind::AnyOf:
                    holds = predicate.values.contains(value.toString());
                    break;
            }
            if (!holds) {
                return false;
            }
        }
    }
    return true;
}

std::vector<HighlightSpan> HighlightQuery::spans(const TSTree* tree, const QString& text, int start, int end,
                                                   const std::function<bool()>& stopped) const {
    std::vector<HighlightSpan> result;
    if (tree == nullptr || start >= end) {
        return result;
    }
    TSQueryCursor* cursor = ts_query_cursor_new();
    ts_query_cursor_set_byte_range(cursor, static_cast<std::uint32_t>(start) * 2, static_cast<std::uint32_t>(end) * 2);
    auto shouldStop = [&stopped] { return stopped && stopped(); };
    TSQueryCursorOptions options{&shouldStop, [](TSQueryCursorState* state) {
        return (*static_cast<decltype(shouldStop)*>(state->payload))();
    }};
    if (stopped) {
        ts_query_cursor_set_match_limit(cursor, kWorkerMatchLimit);
        ts_query_cursor_exec_with_options(cursor, query_, ts_tree_root_node(tree), &options);
    } else {
        ts_query_cursor_exec(cursor, query_, ts_tree_root_node(tree));
    }
    std::vector<OrderedSpan> ordered;
    TSQueryMatch match;
    std::uint32_t captureIndex = 0;
    constexpr std::size_t kMaxWorkerSpans = 65536;
    while ((!stopped || (ordered.size() < kMaxWorkerSpans && !shouldStop()))
           && ts_query_cursor_next_capture(cursor, &match, &captureIndex)) {
        const TSQueryCapture& capture = match.captures[captureIndex];
        const TokenStyle style = captureStyles_[capture.index];
        if (style == TokenStyle::None || !predicatesHold(match.pattern_index, &match, text)) {
            continue;
        }
        const int nodeStart = toChar(ts_node_start_byte(capture.node));
        const int nodeEnd = toChar(ts_node_end_byte(capture.node));
        const int spanStart = std::max(nodeStart, start);
        const int spanEnd = std::min(nodeEnd, end);
        if (spanStart < spanEnd) {
            ordered.push_back({{spanStart, spanEnd, style}, nodeEnd, match.pattern_index});
        }
    }
    ts_query_cursor_delete(cursor);
    // 外層節點先、內層節點後；同一節點依樣式在查詢裡的順序，後寫的蓋掉先寫的
    // Outer nodes before inner ones; on the same node, query order, so a later pattern overrides an earlier one.
    std::stable_sort(ordered.begin(), ordered.end(), [](const OrderedSpan& left, const OrderedSpan& right) {
        if (left.span.start != right.span.start) {
            return left.span.start < right.span.start;
        }
        if (left.nodeEnd != right.nodeEnd) {
            return left.nodeEnd > right.nodeEnd;
        }
        return left.pattern < right.pattern;
    });
    result.reserve(ordered.size());
    for (const OrderedSpan& item : ordered) {
        result.push_back(item.span);
    }
    return result;
}

}  // namespace je
