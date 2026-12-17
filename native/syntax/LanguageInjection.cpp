#include "syntax/LanguageInjection.h"

#include "syntax/PythonNodes.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/SyntaxTree.h"

#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringTokenizer>

namespace je {

namespace {

constexpr int kContextChars = 512;
constexpr int kMaxRuleLine = 4096;

QString firstArgumentOf(const QString& text, TSNode string) {
    const TSNode arguments = ts_node_parent(string);
    if (!py::is(arguments, "argument_list") || !ts_node_eq(ts_node_named_child(arguments, 0), string)) {
        return {};
    }
    const TSNode call = ts_node_parent(arguments);
    return py::is(call, "call") ? py::textOf(text, py::field(call, "function")) : QString();
}

QString pythonLanguage(const QString& text, TSNode node, const QString& decoded) {
    static const QRegularExpression annotation(
        QStringLiteral(R"((?:^|\n)[ \t]*#[ \t]*language[ \t]*=[ \t]*(sql|json|regex|regexp)[ \t]*\n[^\n'"]*$)"),
        QRegularExpression::CaseInsensitiveOption);
    const int start = py::startOf(node);
    const auto note = annotation.matchView(QStringView(text).first(start).last(std::min(start, kContextChars)));
    if (note.hasMatch()) {
        const auto id = note.captured(1).toLower();
        return id == "regexp" ? QStringLiteral("regex") : id;
    }

    const QString function = firstArgumentOf(text, node);
    static const QRegularExpression patternFunction(
        QStringLiteral(R"(^(?:re|regex)\.(?:compile|search|match|fullmatch|split|findall|finditer|sub|subn)$)"));
    static const QRegularExpression databaseCall(QStringLiteral(R"((?:^|\.)(?:execute|executemany|executescript)$)"));
    static const QRegularExpression statement(
        QStringLiteral(R"(^(?:select\s+(?:\*|\d|.*\bfrom\b)|insert\s+into\b|delete\s+from\b|update\s+\S+\s+set\b|)"
                       R"((?:create|drop|alter)\s+(?:table|view|index)\b|with\s+\w+\s+as\s*\())"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    if (patternFunction.match(function).hasMatch()) {
        return QStringLiteral("regex");
    }
    const auto body = QStringView(decoded).trimmed();
    if (function == "json.loads" || ((body.startsWith(u'{') || body.startsWith(u'['))
                                     && !QJsonDocument::fromJson(decoded.toUtf8()).isNull())) {
        return QStringLiteral("json");
    }
    if (databaseCall.match(function).hasMatch() || statement.matchView(body).hasMatch()) {
        return QStringLiteral("sql");
    }
    return {};
}

QList<HighlightSpan> pythonTokens(const QString& text, int limit) {
    const auto* query = highlightQueryFor(QStringLiteral("python"));
    if (!query) {
        return {};
    }
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, grammarFor(QStringLiteral("python")));
    TSTree* tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(text.utf16()),
                                                   static_cast<uint32_t>(text.size()) * 2, TSInputEncodingUTF16LE);
    QList<HighlightSpan> result;
    for (const auto& span : query->spans(tree, text, 0, static_cast<int>(text.size()))) {
        if (result.size() == limit) {
            break;
        }
        result.append(span);
    }
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return result;
}

QList<HighlightSpan> patternTokens(const QString& text, int limit) {
    static const QRegularExpression token(QStringLiteral(R"re((\\.)|(\[(?:\\.|[^\]\\])*\])|([()|.^$])|([?*+]|\{\d+(?:,\d*)?\}))re"));
    auto matches = token.globalMatch(text);
    QList<HighlightSpan> result;
    while (result.size() < limit && matches.hasNext()) {
        const auto match = matches.next();
        const auto style = match.hasCaptured(1) ? TokenStyle::Escape : match.hasCaptured(2) ? TokenStyle::String
                         : match.hasCaptured(3) ? TokenStyle::Operator : TokenStyle::Number;
        result.append({static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedEnd()), style});
    }
    return result;
}

}  // namespace

std::optional<EmbeddedCode> pythonFragment(const QString& text, TSNode node, QList<int>* offsets) {
    const uint32_t children = ts_node_named_child_count(node);
    if (children < 2 || ts_node_has_error(node) || py::is(ts_node_parent(node), "concatenated_string")) {
        return {};
    }
    const TSNode opening = ts_node_named_child(node, 0);
    const TSNode closing = ts_node_named_child(node, children - 1);
    if (!py::is(opening, "string_start") || !py::is(closing, "string_end")) {
        return {};
    }
    EmbeddedCode fragment;
    fragment.start = py::endOf(opening);
    fragment.end = py::startOf(closing);
    fragment.delimiter = py::textOf(text, closing);
    const auto prefix = py::textOf(text, opening).chopped(fragment.delimiter.size()).toLower();
    if ((!prefix.isEmpty() && prefix != "r" && prefix != "u") || fragment.end - fragment.start > EmbeddedCode::kMaxChars) {
        return {};
    }
    const auto contents = QStringView(text).sliced(fragment.start, fragment.end - fragment.start);
    if (prefix == "r") {
        fragment.host = EmbeddedCode::Host::RawPython;
        fragment.text = contents.toString();
    } else {
        auto decoded = decodePythonString(contents);
        if (decoded.offsets.isEmpty()) {
            return {};
        }
        fragment.text = std::move(decoded.text);
        *offsets = std::move(decoded.offsets);
    }
    fragment.language = pythonLanguage(text, node, fragment.text);
    return fragment;
}

QString EmbeddedLanguages::fenceLanguage(QStringView info) const {
    const auto trimmed = info.trimmed();
    qsizetype length = 0;
    while (length < trimmed.size() && !trimmed[length].isSpace()) {
        ++length;
    }
    auto label = trimmed.first(length).toString().toLower();
    if (label.startsWith("{.") && label.endsWith(u'}')) {
        label = label.mid(2, label.size() - 3);
    }
    if (label == "regexp" || label == "regex") {
        return QStringLiteral("regex");
    }
    for (const auto& language : languages_) {
        if (language.id == label || language.extensions.contains(label)) {
            return language.id;
        }
    }
    return {};
}

std::shared_ptr<const HighlightRules> EmbeddedLanguages::rules(const QString& language) {
    if (!compiled_.contains(language)) {
        for (const auto& definition : std::as_const(languages_)) {
            if (definition.id == language && !definition.highlight.isEmpty()) {
                compiled_.insert(language, HighlightRules::compile(definition.highlight, nullptr));
                break;
            }
        }
    }
    return compiled_.value(language);
}

QList<HighlightSpan> EmbeddedLanguages::highlight(const QString& language, const QString& text, int limit, std::stop_token stop) {
    if (limit <= 0 || text.isEmpty() || language.isEmpty() || text.size() > EmbeddedCode::kMaxChars || stop.stop_requested()) {
        return {};
    }
    if (language == "regex") {
        return patternTokens(text, limit);
    }
    if (language == "python") {
        return pythonTokens(text, limit);
    }
    const auto syntax = rules(language);
    if (!syntax) {
        return {};
    }
    int start = 0;
    int state = -1;
    QList<HighlightSpan> spans;
    for (const auto line : QStringTokenizer(text, u'\n')) {
        if (line.size() > kMaxRuleLine || spans.size() >= limit || stop.stop_requested()) {
            break;
        }
        state = syntax->highlightLine(line.toString(), state, [&](int offset, int length, TokenStyle style) {
            if (spans.size() < limit) {
                spans.append({start + offset, start + offset + length, style});
            }
        });
        start += static_cast<int>(line.size()) + 1;
    }
    return spans;
}

}  // namespace je
