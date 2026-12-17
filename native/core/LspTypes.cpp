#include "core/LspTypes.h"

#include <QDir>
#include <QUrl>

#include <algorithm>

namespace je {

namespace {

QString markupToText(const QJsonValue& value) {
    if (value.isString()) {
        return value.toString();
    }
    if (value.isObject()) {
        // MarkupContent 或舊式的 MarkedString {language, value}
        // MarkupContent, or the older MarkedString {language, value}.
        return value.toObject().value("value").toString();
    }
    if (value.isArray()) {
        QStringList parts;
        for (const QJsonValue& part : value.toArray()) {
            const QString text = markupToText(part);
            if (!text.isEmpty()) {
                parts.append(text);
            }
        }
        return parts.join("\n\n");
    }
    return {};
}

LspTextEdit parseTextEdit(const QJsonObject& object) {
    // InsertReplaceEdit 用 insert 範圍，一般的 TextEdit 用 range
    // An InsertReplaceEdit uses its insert range; a plain TextEdit uses range.
    const QJsonValue range = object.contains("range") ? object.value("range") : object.value("insert");
    return {parseRange(range), object.value("newText").toString()};
}

void appendSymbols(const QJsonArray& array, int depth, QList<SymbolEntry>& out) {
    for (const QJsonValue& value : array) {
        const QJsonObject symbol = value.toObject();
        SymbolEntry entry;
        entry.name = symbol.value("name").toString();
        entry.detail = symbol.value("detail").toString();
        entry.kind = symbol.value("kind").toInt();
        entry.depth = depth;
        if (symbol.contains("selectionRange")) {
            entry.position = parseRange(symbol.value("selectionRange")).start;
        } else {
            entry.position = parseRange(symbol.value("location").toObject().value("range")).start;
        }
        out.append(entry);
        appendSymbols(symbol.value("children").toArray(), depth + 1, out);
    }
}

}  // namespace

QString pathToUri(const QString& path) {
    return QUrl::fromLocalFile(QDir::cleanPath(path)).toString(QUrl::FullyEncoded);
}

QString uriToPath(const QString& uri) {
    return QDir::cleanPath(QUrl(uri).toLocalFile());
}

QString pathKey(const QString& path) {
    if (path.isEmpty()) {
        return {};
    }
    const QString cleaned = QDir::cleanPath(QDir(path).absolutePath());
#ifdef Q_OS_WIN
    return cleaned.toLower();
#else
    return cleaned;
#endif
}

QJsonObject toJson(const LspPosition& position) {
    return {{"line", position.line}, {"character", position.character}};
}

QJsonObject toJson(const LspRange& range) {
    return {{"start", toJson(range.start)}, {"end", toJson(range.end)}};
}

LspPosition parsePosition(const QJsonValue& value) {
    const QJsonObject object = value.toObject();
    return {object.value("line").toInt(), object.value("character").toInt()};
}

LspRange parseRange(const QJsonValue& value) {
    const QJsonObject object = value.toObject();
    return {parsePosition(object.value("start")), parsePosition(object.value("end"))};
}

QList<Diagnostic> parseDiagnostics(const QJsonArray& array) {
    QList<Diagnostic> result;
    result.reserve(array.size());
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        Diagnostic diagnostic;
        diagnostic.range = parseRange(object.value("range"));
        const int severity = object.value("severity").toInt(1);
        diagnostic.severity = static_cast<DiagnosticSeverity>(std::clamp(severity, 1, 4));
        diagnostic.message = object.value("message").toString();
        diagnostic.source = object.value("source").toString();
        const QJsonValue code = object.value("code");
        diagnostic.code = code.isDouble() ? QString::number(code.toInt()) : code.toString();
        result.append(diagnostic);
    }
    return result;
}

QList<LspLocation> parseLocations(const QJsonValue& result) {
    QList<LspLocation> locations;
    const QJsonArray array = result.isArray() ? result.toArray() : QJsonArray{result};
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        if (object.contains("targetUri")) {
            const QJsonValue range =
                object.contains("targetSelectionRange") ? object.value("targetSelectionRange") : object.value("targetRange");
            locations.append({uriToPath(object.value("targetUri").toString()), parseRange(range)});
        } else if (object.contains("uri")) {
            locations.append({uriToPath(object.value("uri").toString()), parseRange(object.value("range"))});
        }
    }
    return locations;
}

QString parseHoverText(const QJsonValue& result) {
    if (!result.isObject()) {
        return {};
    }
    return markupToText(result.toObject().value("contents")).trimmed();
}

QList<CompletionEntry> parseCompletions(const QJsonValue& result) {
    const QJsonArray items = result.isArray() ? result.toArray() : result.toObject().value("items").toArray();
    QList<CompletionEntry> entries;
    entries.reserve(items.size());
    for (const QJsonValue& value : items) {
        const QJsonObject item = value.toObject();
        CompletionEntry entry;
        entry.label = item.value("label").toString();
        entry.detail = item.value("detail").toString();
        entry.filterText = item.value("filterText").toString(entry.label);
        entry.sortText = item.value("sortText").toString(entry.label);
        entry.insertText = item.value("insertText").toString(entry.label);
        entry.kind = item.value("kind").toInt();
        if (item.value("textEdit").isObject()) {
            entry.hasEdit = true;
            entry.edit = parseTextEdit(item.value("textEdit").toObject());
        }
        entries.append(entry);
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const CompletionEntry& left, const CompletionEntry& right) { return left.sortText < right.sortText; });
    return entries;
}

QList<LspTextEdit> parseTextEdits(const QJsonValue& result) {
    QList<LspTextEdit> edits;
    for (const QJsonValue& value : result.toArray()) {
        edits.append(parseTextEdit(value.toObject()));
    }
    return edits;
}

QString applyTextEdits(const QString& text, QList<LspTextEdit> edits) {
    // 每行起點的位置，用來把 LSP 位置換成字元位置
    // Where each line starts, to turn LSP positions into character positions.
    QList<qsizetype> lineStarts{0};
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == u'\n') {
            lineStarts.append(i + 1);
        }
    }
    const auto offset = [&text, &lineStarts](const LspPosition& position) -> qsizetype {
        if (position.line < 0) {
            return 0;
        }
        if (position.line >= lineStarts.size()) {
            return text.size();
        }
        const qsizetype start = lineStarts[position.line];
        const qsizetype end = position.line + 1 < lineStarts.size() ? lineStarts[position.line + 1] - 1 : text.size();
        return std::clamp<qsizetype>(start + position.character, start, end);
    };
    // 從後往前套用，前面的位置才不會被推移 / Applied back to front so earlier positions stay valid.
    std::stable_sort(edits.begin(), edits.end(), [](const LspTextEdit& left, const LspTextEdit& right) {
        if (left.range.start.line != right.range.start.line) {
            return left.range.start.line > right.range.start.line;
        }
        return left.range.start.character > right.range.start.character;
    });
    QString result = text;
    for (const LspTextEdit& edit : edits) {
        const qsizetype start = offset(edit.range.start);
        const qsizetype end = std::max(start, offset(edit.range.end));
        result.replace(start, end - start, edit.newText);
    }
    return result;
}

QHash<QString, QList<LspTextEdit>> parseWorkspaceEdit(const QJsonValue& result) {
    QHash<QString, QList<LspTextEdit>> byPath;
    const QJsonObject edit = result.toObject();
    const QJsonObject changes = edit.value("changes").toObject();
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        byPath[uriToPath(it.key())].append(parseTextEdits(it.value()));
    }
    for (const QJsonValue& value : edit.value("documentChanges").toArray()) {
        const QJsonObject change = value.toObject();
        // 只處理文字編輯；建立、改名、刪除檔案的操作不在這裡做
        // Only text edits; creating, renaming or deleting files is not handled here.
        if (!change.contains("textDocument")) {
            continue;
        }
        const auto document = change.value("textDocument").toObject();
        const QString path = uriToPath(document.value("uri").toString());
        auto edits = parseTextEdits(change.value("edits"));
        for (auto& item : edits) {
            item.version = document.value("version").toInt(-1);
        }
        byPath[path].append(std::move(edits));
    }
    return byPath;
}

WorkspaceEdits checkedWorkspaceEdit(const QJsonValue& result) {
    const auto valid = [](const QString& uri, const QJsonValue& edits) {
        if (!QUrl(uri).isLocalFile() || !QDir::isAbsolutePath(uriToPath(uri)) || !edits.isArray()) {
            return false;
        }
        for (const auto& raw : edits.toArray()) {
            const auto edit = raw.toObject();
            const auto range = edit.value("range").toObject();
            if (!edit.value("newText").isString()) {
                return false;
            }
            for (const auto& end : {QStringLiteral("start"), QStringLiteral("end")}) {
                const auto position = range.value(end).toObject();
                if (position.value("line").toInt(-1) < 0 || position.value("character").toInt(-1) < 0) {
                    return false;
                }
            }
        }
        return true;
    };
    const QJsonObject object = result.toObject();
    const QJsonObject changes = object.value("changes").toObject();
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        if (!valid(it.key(), it.value())) {
            return {};
        }
    }
    for (const auto& raw : object.value("documentChanges").toArray()) {
        const auto change = raw.toObject();
        const auto uri = change.value("textDocument").toObject().value("uri").toString();
        if (change.contains("kind") || !valid(uri, change.value("edits"))) {
            return {};
        }
    }
    return parseWorkspaceEdit(result);
}

QList<SymbolEntry> parseDocumentSymbols(const QJsonValue& result) {
    QList<SymbolEntry> symbols;
    appendSymbols(result.toArray(), 0, symbols);
    std::stable_sort(symbols.begin(), symbols.end(), [](const SymbolEntry& left, const SymbolEntry& right) {
        return left.position.line < right.position.line;
    });
    return symbols;
}

QString symbolKindName(int kind) {
    static const QStringList names = {
        "",         "file",     "module",   "namespace", "package",   "class",    "method",
        "property", "field",    "ctor",     "enum",      "interface", "function", "variable",
        "constant", "string",   "number",   "boolean",   "array",     "object",   "key",
        "null",     "enum member", "struct", "event",    "operator",  "type parameter",
    };
    return kind >= 0 && kind < names.size() ? names[kind] : QString();
}

QString completionKindMarker(int kind) {
    // 依 LSP CompletionItemKind 的編號 / Indexed by LSP CompletionItemKind.
    static const QStringList markers = {
        " ", "t", "m", "f", "c", "F", "v", "C", "I", "M", "p", "u", "V", "e", "k",
        "s", "c", "f", "r", "d", "E", "K", "S", "e", "o", "T",
    };
    return kind >= 0 && kind < markers.size() ? markers[kind] : QStringLiteral(" ");
}

}  // namespace je
