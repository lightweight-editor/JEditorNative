// 離線 JSON、JSONC 與 Markdown 文件分析 / Offline JSON, JSONC and Markdown analysis.
#include "core/JsonPath.h"
#include "core/JsonRpcFraming.h"
#include "core/LspTypes.h"

#include <QJsonDocument>
#include <QRegularExpression>

#include <cstdio>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

// 結果數量上限，病態的大文件也不會產生過大的回覆 / Result limits, so a pathological document cannot produce a huge reply.
constexpr qsizetype kMaxSymbols = 4096;
constexpr qsizetype kMaxFolds = 4096;
constexpr qsizetype kMaxCompletions = 256;
constexpr int kReadChunk = 16384;
// LSP 規格裡的列舉值 / Enumeration values from the LSP specification.
constexpr int kSeverityError = 1;
constexpr int kSeverityWarning = 2;
constexpr int kSymbolProperty = 7;
constexpr int kSymbolString = 15;
constexpr int kCompletionValue = 12;
constexpr int kCompletionReference = 18;
constexpr int kSyncFull = 1;
constexpr int kMethodNotFound = -32601;

struct Analysis {
    QJsonArray diagnostics;
    QJsonArray symbols;
    QJsonArray completions;
    QJsonArray folds;

    void warn(int line, int column, const QString& message, int severity = kSeverityWarning) {
        const auto range = je::toJson(je::LspRange{{line, column}, {line, column}});
        diagnostics.append(QJsonObject{{"range", range}, {"message", message}, {"source", "JEditorDocs"}, {"severity", severity}});
    }

    void symbol(int line, int column, const QString& name, int kind, int sourceLength = -1) {
        if (symbols.size() >= kMaxSymbols) {
            return;
        }
        const int length = sourceLength < 0 ? static_cast<int>(name.size()) : sourceLength;
        const auto range = je::toJson(je::LspRange{{line, column}, {line, column + length}});
        symbols.append(QJsonObject{{"name", name}, {"kind", kind}, {"range", range}, {"selectionRange", range}});
    }

    void fold(int start, int end) {
        if (end > start && folds.size() < kMaxFolds) {
            folds.append(QJsonObject{{"startLine", start}, {"endLine", end}});
        }
    }
};

Analysis markdown(const QString& text) {
    Analysis result;
    static const QRegularExpression marker(R"(^ {0,3}(#{1,6}(?=\s|$)|~{3,}|\x60{3,})(.*)$)");
    QList<QPair<int, int>> headings;
    QString fence;
    int start = 0;
    const auto lines = QStringView(text).split(u'\n');
    for (int i = 0; i < lines.size(); ++i) {
        const auto match = marker.matchView(lines.at(i));
        if (!match.hasMatch()) {
            continue;
        }
        const auto token = match.captured(1);
        const auto tail = match.captured(2).trimmed();
        if (!fence.isEmpty()) {
            if (token.startsWith(fence) && tail.isEmpty()) {
                result.fold(start, i);
                fence.clear();
            }
        } else if (token.front() != u'#') {
            fence = token;
            start = i;
        } else if (!tail.isEmpty()) {
            const int level = static_cast<int>(token.size());
            while (!headings.isEmpty() && headings.last().first >= level) {
                result.fold(headings.takeLast().second, i - 1);
            }
            headings.append({level, i});
            result.symbol(i, static_cast<int>(lines.at(i).indexOf(tail, match.capturedEnd(1))), tail, kSymbolString);
            if (result.completions.size() < kMaxCompletions) {
                static const QRegularExpression unsafe(R"([^\p{L}\p{M}\p{N} _-])");
                QString slug = tail.toLower();
                slug.remove(unsafe);
                slug.replace(u' ', u'-');
                if (!slug.isEmpty()) {
                    result.completions.append(QJsonObject{{"label", slug}, {"detail", tail}, {"kind", kCompletionReference}});
                }
            }
        }
    }
    for (const auto& heading : headings) {
        result.fold(heading.second, static_cast<int>(lines.size()) - 1);
    }
    if (!fence.isEmpty()) {
        result.warn(start, 0, QStringLiteral("Unclosed code fence"));
    }
    return result;
}

Analysis json(const QString& text, bool comments) {
    Analysis result;
    for (const auto* literal : {"true", "false", "null"}) {
        result.completions.append(QJsonObject{{"label", literal}, {"kind", kCompletionValue}});
    }
    // 診斷、格式化和 JSONPath 共用語法。顯示解碼後的鍵，選取範圍仍依原文。
    // Diagnostics, formatting and JSONPath share a parser. Display decoded names but select source spans.
    const std::atomic_bool cancel{false};
    const auto outline = je::jsonOutline(text, comments, cancel);
    if (!outline.error.message.isEmpty()) {
        result.warn(outline.error.line - 1, outline.error.column - 1, outline.error.message, kSeverityError);
        return result;
    }
    for (const auto& key : outline.keys) {
        result.symbol(key.line, key.column, key.name, kSymbolProperty, key.length);
    }
    for (const auto& fold : outline.folds) {
        result.fold(fold.startLine, fold.endLine);
    }
    return result;
}

void send(QJsonObject message) {
    message.insert("jsonrpc", "2.0");
    const auto bytes = je::MessageFramer::encode(message);
    std::fwrite(bytes.constData(), 1, bytes.size(), stdout);
    std::fflush(stdout);
}

}  // namespace

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    je::MessageFramer framer;
    QHash<QString, Analysis> documents;
    QHash<QString, QString> languages;
    char buffer[kReadChunk];
    for (;;) {
#ifdef _WIN32
        const int size = _read(_fileno(stdin), buffer, sizeof(buffer));
#else
        const auto size = read(STDIN_FILENO, buffer, sizeof(buffer));
#endif
        if (size <= 0) {
            return 0;
        }
        framer.append(QByteArray(buffer, size));
        while (const auto body = framer.next()) {
            const auto request = QJsonDocument::fromJson(*body).object();
            const auto method = request.value("method").toString();
            const auto params = request.value("params").toObject();
            const auto doc = params.value("textDocument").toObject();
            const auto uri = doc.value("uri").toString();
            QJsonValue result;
            if (method == "exit") {
                return 0;
            }
            if (method == "initialize") {
                const QJsonObject caps{{"textDocumentSync", kSyncFull}, {"documentSymbolProvider", true},
                                       {"foldingRangeProvider", true}, {"completionProvider", QJsonObject{}}};
                result = QJsonObject{{"capabilities", caps}};
            } else if (method == "textDocument/didClose") {
                documents.remove(uri);
                languages.remove(uri);
                send({{"method", "textDocument/publishDiagnostics"},
                      {"params", QJsonObject{{"uri", uri}, {"diagnostics", QJsonArray{}}}}});
            } else if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
                const bool open = method == "textDocument/didOpen";
                if (open) {
                    languages.insert(uri, doc.value("languageId").toString());
                }
                const auto changes = params.value("contentChanges").toArray();
                if (!open && (changes.isEmpty() || !documents.contains(uri))) {
                    continue;
                }
                const auto text = (open ? doc : changes.last().toObject()).value("text").toString();
                const auto language = languages.value(uri);
                auto& analysis = documents[uri];
                analysis = language == "markdown" ? markdown(text) : json(text, language == "jsonc");
                send({{"method", "textDocument/publishDiagnostics"},
                      {"params", QJsonObject{{"uri", uri}, {"version", doc.value("version")}, {"diagnostics", analysis.diagnostics}}}});
            } else if (method == "textDocument/completion") {
                result = documents.value(uri).completions;
            } else if (method == "textDocument/documentSymbol") {
                result = documents.value(uri).symbols;
            } else if (method == "textDocument/foldingRange") {
                result = documents.value(uri).folds;
            } else if (request.contains("id") && method != "shutdown") {
                send({{"id", request.value("id")}, {"error", QJsonObject{{"code", kMethodNotFound}, {"message", "Method not found"}}}});
                continue;
            }
            if (request.contains("id")) {
                send({{"id", request.value("id")}, {"result", result}});
            }
        }
    }
}
