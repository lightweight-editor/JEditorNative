#include "core/SemanticTokens.h"

#include <algorithm>
#include <limits>

namespace je {

namespace {

constexpr int kFieldsPerToken = 5;
constexpr int kModifierBits = 32;

SemanticKind kindFor(const QString& type, bool constant) {
    static const QHash<QString, SemanticKind> kinds{
        {"class", SemanticKind::Type},         {"type", SemanticKind::Type},
        {"enum", SemanticKind::Type},          {"interface", SemanticKind::Type},
        {"struct", SemanticKind::Type},        {"typeParameter", SemanticKind::Type},
        {"function", SemanticKind::Function},  {"method", SemanticKind::Function},
        {"property", SemanticKind::Property},  {"parameter", SemanticKind::Parameter},
        {"namespace", SemanticKind::Variable}, {"enumMember", SemanticKind::Constant},
        {"decorator", SemanticKind::Decorator}, {"builtinConstant", SemanticKind::ConstantBuiltin},
        {"selfParameter", SemanticKind::Self}, {"clsParameter", SemanticKind::Self},
    };
    if (type == QStringLiteral("variable")) {
        return constant ? SemanticKind::Constant : SemanticKind::Variable;
    }
    return kinds.value(type, SemanticKind::None);
}

bool before(const SemanticToken& token, const LspPosition& position) {
    return token.line < position.line || (token.line == position.line && token.start < position.character);
}

}  // namespace

SemanticLegend parseSemanticLegend(const QJsonObject& capabilities) {
    const QJsonObject provider = capabilities.value("semanticTokensProvider").toObject();
    const QJsonObject legend = provider.value("legend").toObject();
    const auto offered = [&provider](const char* name) {
        const QJsonValue value = provider.value(QLatin1StringView(name));
        return value.toBool() || value.isObject();
    };
    SemanticLegend parsed;
    for (const QJsonValue& type : legend.value("tokenTypes").toArray()) {
        parsed.types.append(type.toString());
    }
    for (const QJsonValue& modifier : legend.value("tokenModifiers").toArray()) {
        parsed.modifiers.append(modifier.toString());
    }
    parsed.full = offered("full");
    parsed.range = offered("range");
    return parsed;
}

QList<SemanticToken> decodeSemanticTokens(const QJsonValue& result, const SemanticLegend& legend) {
    const QJsonArray data = result.toObject().value("data").toArray();
    const qsizetype readonlyBit = legend.modifiers.indexOf(QStringLiteral("readonly"));
    const quint32 readonly = readonlyBit >= 0 && readonlyBit < kModifierBits ? 1U << readonlyBit : 0U;
    QList<SemanticKind> plain;
    QList<SemanticKind> constant;
    for (const QString& type : legend.types) {
        plain.append(kindFor(type, false));
        constant.append(kindFor(type, true));
    }
    QList<SemanticToken> tokens;
    tokens.reserve(data.size() / kFieldsPerToken);
    qint64 line = 0;
    qint64 start = 0;
    constexpr qint64 kLimit = std::numeric_limits<int>::max();
    for (qsizetype i = 0; i + kFieldsPerToken <= data.size(); i += kFieldsPerToken) {
        const qint64 lineDelta = data.at(i).toInteger(-1);
        const qint64 startDelta = data.at(i + 1).toInteger(-1);
        const qint64 length = data.at(i + 2).toInteger(-1);
        const qint64 type = data.at(i + 3).toInteger(-1);
        const auto modifiers = static_cast<quint32>(data.at(i + 4).toInteger());
        if (lineDelta < 0 || startDelta < 0 || length < 0 || type < 0 || lineDelta > kLimit || startDelta > kLimit || length > kLimit) {
            break;
        }
        line += lineDelta;
        start = lineDelta > 0 ? startDelta : start + startDelta;
        if (line > kLimit || start > kLimit) {
            break;
        }
        const SemanticKind kind = ((modifiers & readonly) != 0 ? constant : plain).value(type, SemanticKind::None);
        if (kind != SemanticKind::None && length > 0) {
            tokens.append({static_cast<int>(line), static_cast<int>(start), static_cast<int>(length), kind});
        }
    }
    return tokens;
}

std::span<const SemanticToken> SemanticTokenMap::line(int line) const {
    const auto first = std::partition_point(tokens_.cbegin(), tokens_.cend(), [line](const SemanticToken& token) { return token.line < line; });
    const auto last = std::partition_point(first, tokens_.cend(), [line](const SemanticToken& token) { return token.line == line; });
    return {first, last};
}

QList<int> SemanticTokenMap::replace(int first, int last, const QList<SemanticToken>& tokens) {
    const auto inRange = [first, last](const SemanticToken& token) { return token.line >= first && token.line <= last; };
    QList<SemanticToken> fresh;
    std::copy_if(tokens.cbegin(), tokens.cend(), std::back_inserter(fresh), inRange);
    const auto begin = std::partition_point(tokens_.cbegin(), tokens_.cend(), [first](const SemanticToken& token) { return token.line < first; });
    const auto end = std::partition_point(begin, tokens_.cend(), [last](const SemanticToken& token) { return token.line <= last; });

    // 逐行比較新舊，只有不同的行要重新上色 / Compare line by line, so only lines that differ are coloured again.
    QList<int> changed;
    auto old = begin;
    auto now = fresh.cbegin();
    while (old != end || now != fresh.cend()) {
        const int line = std::min(old != end ? old->line : std::numeric_limits<int>::max(),
                                  now != fresh.cend() ? now->line : std::numeric_limits<int>::max());
        const auto onLine = [line](const SemanticToken& token) { return token.line == line; };
        const auto oldLast = std::partition_point(old, end, onLine);
        const auto nowLast = std::partition_point(now, fresh.cend(), onLine);
        if (!std::equal(old, oldLast, now, nowLast)) {
            changed.append(line);
        }
        old = oldLast;
        now = nowLast;
    }
    if (!changed.isEmpty()) {
        QList<SemanticToken> merged(tokens_.cbegin(), begin);
        merged.append(fresh);
        merged.append(QList<SemanticToken>(end, tokens_.cend()));
        tokens_ = std::move(merged);
    }
    return changed;
}

void SemanticTokenMap::applyEdit(const LspPosition& start, const LspPosition& oldEnd, const LspPosition& newEnd) {
    if (tokens_.isEmpty()) {
        return;
    }
    const int lineDelta = newEnd.line - oldEnd.line;
    const int columnDelta = newEnd.character - oldEnd.character;
    const bool oneLine = start.line == oldEnd.line && start.line == newEnd.line;
    QList<SemanticToken> moved;
    moved.reserve(tokens_.size());
    for (SemanticToken token : std::as_const(tokens_)) {
        const LspPosition end{token.line, token.start + token.length};
        const bool endsBefore = end.line < start.line || (end.line == start.line && end.character < start.character);
        if (endsBefore) {
            moved.append(token);
            continue;
        }
        if (!before(token, oldEnd)) {
            // 在編輯之後：同一行的移動欄位，其他的只移動行 / After the edit: same line moves by column, the rest by line only.
            token.start += token.line == oldEnd.line ? columnDelta : 0;
            token.line += lineDelta;
            moved.append(token);
            continue;
        }
        const bool inside = oneLine && token.line == start.line && token.start <= start.character
                            && oldEnd.character <= token.start + token.length;
        if (inside && token.length + columnDelta > 0) {
            token.length += columnDelta;
            moved.append(token);
        }
    }
    tokens_ = std::move(moved);
}

}  // namespace je
