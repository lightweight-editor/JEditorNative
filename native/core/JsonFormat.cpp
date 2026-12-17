#include "core/JsonFormat.h"

#include <QCoreApplication>
#include <algorithm>

namespace je {

namespace {

constexpr int kMaxDepth = 256;
constexpr int kMaxIndent = 16;
constexpr qsizetype kMaxOutput = 4 * 1024 * 1024;

struct Printer {
    QString out;
    QString closing;
    int indentWidth = 4;

    void newline() {
        while (out.endsWith(u' ')) {
            out.chop(1);
        }
        // 只合併排版器自己的空行，保留多行註解原文。
        // Collapse only the formatter's line breaks. Blank lines inside comments are significant.
        if (!out.endsWith(u'\n')) {
            out += u'\n';
        }
        out += QString(closing.size() * indentWidth, u' ');
    }
};

// 讀一個字串或註解，回傳結束後的位置；沒有結束時回傳 -1
// Read one string or comment and return the position after it, or -1 when it never ends.
qsizetype skipString(const QString& text, qsizetype start) {
    for (qsizetype i = start + 1; i < text.size(); ++i) {
        if (text[i] == u'\\') {
            ++i;
        } else if (text[i] == u'"') {
            return i + 1;
        } else if (text[i] == u'\n') {
            return -1;
        }
    }
    return -1;
}

qsizetype skipComment(const QString& text, qsizetype start) {
    if (text[start + 1] == u'/') {
        const qsizetype end = text.indexOf(u'\n', start);
        return end < 0 ? text.size() : end;
    }
    const qsizetype end = text.indexOf(QStringLiteral("*/"), start + 2);
    return end < 0 ? -1 : end + 2;
}

// 下一個不是空白的字元 / The next character that is not whitespace.
QChar nextSignificant(const QString& text, qsizetype from) {
    for (qsizetype i = from; i < text.size(); ++i) {
        if (!text[i].isSpace()) {
            return text[i];
        }
    }
    return {};
}

bool appendToken(Printer& printer, const QString& text, qsizetype i) {
    const QChar ch = text[i];
    if (ch == u'{' || ch == u'[') {
        if (printer.closing.size() == kMaxDepth) {
            return false;
        }
        const auto close = ch == u'{' ? u'}' : u']';
        printer.closing += close;
        printer.out += ch;
        if (nextSignificant(text, i + 1) != close) {
            printer.newline();
        }
    } else if (ch == u'}' || ch == u']') {
        if (!printer.closing.endsWith(ch)) {
            return false;
        }
        printer.closing.chop(1);
        if (!printer.out.endsWith(ch == u'}' ? u'{' : u'[')) {
            printer.newline();
        }
        printer.out += ch;
    } else if (ch == u',') {
        printer.out += ch;
        printer.newline();
    } else if (ch == u':') {
        printer.out += QStringLiteral(": ");
    } else {
        printer.out += ch;
    }
    return true;
}

}  // namespace

std::optional<QString> formatJson(const QString& text, int indentWidth, QString* error, const std::atomic_bool* cancel) {
    Printer printer;
    printer.indentWidth = std::clamp(indentWidth, 0, kMaxIndent);
    const auto fail = [error](const QString& reason) -> std::optional<QString> {
        if (error) {
            *error = reason;
        }
        return std::nullopt;
    };
    const auto tooLarge = [] {
        return QCoreApplication::translate("JsonFormat", "The JSON document is too large or deeply nested to format.");
    };
    if (text.size() > kMaxOutput) {
        return fail(tooLarge());
    }
    for (qsizetype i = 0; i < text.size();) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            return std::nullopt;
        }
        if (printer.out.size() >= kMaxOutput) {
            return fail(tooLarge());
        }
        const QChar ch = text[i];
        if (ch.isSpace()) {
            ++i;
            continue;
        }
        if (ch == u'"' || (ch == u'/' && i + 1 < text.size() && (text[i + 1] == u'/' || text[i + 1] == u'*'))) {
            const qsizetype end = ch == u'"' ? skipString(text, i) : skipComment(text, i);
            if (end < 0) {
                return fail(QCoreApplication::translate("JsonFormat", "Unterminated string or comment at offset %1").arg(i));
            }
            // 註解放在自己那一行，前面已有內容時空一格 / A comment keeps to its line, one space after content.
            if (ch == u'/' && !printer.out.isEmpty() && !printer.out.endsWith(u' ') && !printer.out.endsWith(u'\n')) {
                printer.out += u' ';
            }
            printer.out += QStringView(text).mid(i, end - i);
            if (ch == u'/' && text[i + 1] == u'/') {
                printer.newline();
            }
            i = end;
            continue;
        }
        if (!appendToken(printer, text, i)) {
            return fail(ch == u'[' || ch == u'{' ? tooLarge() : QCoreApplication::translate("JsonFormat", "Unbalanced brackets"));
        }
        ++i;
    }
    if (!printer.closing.isEmpty()) {
        return fail(QCoreApplication::translate("JsonFormat", "Unbalanced brackets"));
    }
    if (printer.out.size() >= kMaxOutput) {
        return fail(tooLarge());
    }
    if (!printer.out.endsWith(u'\n')) {
        printer.out += u'\n';
    }
    return printer.out;
}

}  // namespace je
