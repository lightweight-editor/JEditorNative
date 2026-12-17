#include "core/JsonFormat.h"

#include <QCoreApplication>
#include <QStringList>

namespace je {

namespace {

// 排版狀態：輸出、縮排深度、目前行是否已有內容 / Formatter state: output, depth, whether the line has content.
struct Printer {
    QString out;
    int depth = 0;
    int indentWidth = 4;

    void newline() {
        while (out.endsWith(u' ')) {
            out.chop(1);
        }
        out += u'\n' + QString(depth * indentWidth, u' ');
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

bool handlePunctuation(Printer& printer, const QString& text, qsizetype i) {
    const QChar ch = text[i];
    if (ch == u'{' || ch == u'[') {
        const QChar close = ch == u'{' ? u'}' : u']';
        printer.out += ch;
        if (nextSignificant(text, i + 1) != close) {
            ++printer.depth;
            printer.newline();
        }
        return true;
    }
    if (ch == u'}' || ch == u']') {
        const bool empty = printer.out.endsWith(ch == u'}' ? u'{' : u'[');
        if (!empty) {
            --printer.depth;
            printer.newline();
        }
        printer.out += ch;
        return true;
    }
    if (ch == u',') {
        printer.out += ch;
        printer.newline();
        return true;
    }
    if (ch == u':') {
        printer.out += QStringLiteral(": ");
        return true;
    }
    return false;
}

}  // namespace

std::optional<QString> formatJson(const QString& text, int indentWidth, QString* error) {
    Printer printer;
    printer.indentWidth = indentWidth;
    for (qsizetype i = 0; i < text.size();) {
        const QChar ch = text[i];
        if (ch.isSpace()) {
            ++i;
            continue;
        }
        if (ch == u'"' || (ch == u'/' && i + 1 < text.size() && (text[i + 1] == u'/' || text[i + 1] == u'*'))) {
            const qsizetype end = ch == u'"' ? skipString(text, i) : skipComment(text, i);
            if (end < 0) {
                if (error != nullptr) {
                    *error = QCoreApplication::translate("JsonFormat", "Unterminated string or comment at offset %1").arg(i);
                }
                return std::nullopt;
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
        if (!handlePunctuation(printer, text, i)) {
            printer.out += ch;
        }
        ++i;
    }
    if (printer.depth != 0) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("JsonFormat", "Unbalanced brackets");
        }
        return std::nullopt;
    }
    // 註解後的換行可能留下空白行 / A line break after a comment can leave blank lines behind.
    QStringList lines = printer.out.split(u'\n');
    lines.removeIf([](const QString& line) { return line.trimmed().isEmpty(); });
    return lines.join(u'\n') + u'\n';
}

}  // namespace je
