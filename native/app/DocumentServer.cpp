// 離線 JSON、JSONC 與 Markdown 文件分析 / Offline JSON, JSONC and Markdown analysis.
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

struct Analysis {
    QJsonArray diagnostics;
    QJsonArray symbols;
    QJsonArray completions;
    QJsonArray folds;

    void warn(int line, int column, const QString& message, int severity = 2) {
        const auto range = je::toJson(je::LspRange{{line, column}, {line, column}});
        diagnostics.append(QJsonObject{{"range", range}, {"message", message}, {"source", "JEditorDocs"}, {"severity", severity}});
    }

    void symbol(int line, int column, const QString& name, int kind) {
        if (symbols.size() >= 4096) {
            return;
        }
        const auto range = je::toJson(je::LspRange{{line, column}, {line, column + static_cast<int>(name.size())}});
        symbols.append(QJsonObject{{"name", name}, {"kind", kind}, {"range", range}, {"selectionRange", range}});
    }

    void fold(int start, int end) {
        if (end > start && folds.size() < 4096) {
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
            result.symbol(i, static_cast<int>(lines.at(i).indexOf(tail, match.capturedEnd(1))), tail, 15);
            if (result.completions.size() < 256) {
                QString slug = tail.toLower();
                slug.remove(QRegularExpression(R"([^\p{L}\p{M}\p{N} _-])"));
                slug.replace(u' ', u'-');
                if (!slug.isEmpty()) {
                    result.completions.append(QJsonObject{{"label", slug}, {"detail", tail}, {"kind", 18}});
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

Analysis json(QString text, bool comments) {
    Analysis result;
    for (const auto* literal : {"true", "false", "null"}) {
        result.completions.append(QJsonObject{{"label", literal}, {"kind", 12}});
    }
    // 留下換行與 UTF-16 位置，字串裡的斜線不算註解。
    // Preserve newlines and UTF-16 offsets. Slashes inside strings are literal.
    QList<int> openings;
    int line = 0;
    qsizetype lineStart = 0;
    qsizetype previous = -1;
    qsizetype beforePrevious = -1;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == u'\n') {
            ++line;
            lineStart = i + 1;
        }
        if (c.isSpace()) {
            continue;
        }
        if (comments && c == u'/' && i + 1 < text.size() && (text.at(i + 1) == u'/' || text.at(i + 1) == u'*')) {
            const bool block = text.at(i + 1) == u'*';
            const auto end = block ? text.indexOf("*/", i + 2) : text.indexOf(u'\n', i + 2);
            if (block && end < 0) {
                result.warn(line, static_cast<int>(i - lineStart), QStringLiteral("Unclosed block comment"), 1);
                return result;
            }
            const qsizetype limit = end < 0 ? text.size() : end + (block ? 2 : 0);
            for (; i < limit; ++i) {
                if (text.at(i) == u'\n') {
                    ++line;
                    lineStart = i + 1;
                } else {
                    text[i] = u' ';
                }
            }
            --i;
            continue;
        }
        if (c == u'"') {
            const auto begin = ++i;
            while (i < text.size() && text.at(i) != u'"' && text.at(i) != u'\n') {
                if (text.at(i) == u'\\' && i + 1 < text.size()) {
                    ++i;
                }
                ++i;
            }
            if (i >= text.size() || text.at(i) != u'"') {
                break;
            }
            auto next = i + 1;
            while (next < text.size() && text.at(next).isSpace()) {
                ++next;
            }
            if (next < text.size() && text.at(next) == u':' && i > begin) {
                result.symbol(line, static_cast<int>(begin - lineStart), text.mid(begin, i - begin), 7);
            }
        } else if (c == u'{' || c == u'[') {
            openings.append(line);
        } else if (c == u'}' || c == u']') {
            if (comments && beforePrevious >= 0 && text.at(previous) == u','
                && !QStringLiteral("[{,:").contains(text.at(beforePrevious))) {
                text[previous] = u' ';
            }
            if (!openings.isEmpty()) {
                result.fold(openings.takeLast(), line);
            }
        }
        beforePrevious = previous;
        previous = i;
    }
    const auto bytes = text.toUtf8();
    QJsonParseError error;
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    QJsonValue::fromJson(bytes, &error);
#else
    const auto wrapped = QJsonDocument::fromJson("[" + bytes + "]", &error);
    if (error.error == QJsonParseError::NoError && wrapped.array().size() != 1) {
        error.error = QJsonParseError::IllegalValue;
    }
    --error.offset;
#endif
    if (error.error != QJsonParseError::NoError) {
        const auto prefix = QString::fromUtf8(bytes.left(qBound(0, error.offset, static_cast<int>(bytes.size()))));
        result.warn(static_cast<int>(prefix.count(u'\n')), static_cast<int>(prefix.size() - prefix.lastIndexOf(u'\n') - 1),
                    error.errorString(), 1);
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
    char buffer[16384];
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
                const QJsonObject caps{{"textDocumentSync", 1}, {"documentSymbolProvider", true},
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
                send({{"id", request.value("id")}, {"error", QJsonObject{{"code", -32601}, {"message", "Method not found"}}}});
                continue;
            }
            if (request.contains("id")) {
                send({{"id", request.value("id")}, {"result", result}});
            }
        }
    }
}
