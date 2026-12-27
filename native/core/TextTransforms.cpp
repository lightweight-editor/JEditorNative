#include "core/TextTransforms.h"

#include "core/TextIndent.h"

#include <QByteArray>
#include <QRegularExpression>
#include <QSet>
#include <QHash>
#include <QUrl>

#include <functional>
#include <limits>

#include <algorithm>

namespace je::text {

namespace {

constexpr int kHexBase = 16;
constexpr int kBinaryBase = 2;
constexpr int kOctalBase = 8;
constexpr int kDecimalBase = 10;
constexpr int kUnicodeEscapeDigits = 4;
constexpr char16_t kFirstPrintable = 0x20;

// 處理行清單時保留最後的換行 / Keep a trailing line break when working on a list of lines.
QString mapLines(const QString& text, const std::function<QStringList(QStringList)>& transform) {
    const bool trailing = text.endsWith(u'\n');
    QStringList lines = text.split(u'\n');
    if (trailing) {
        lines.removeLast();
    }
    QString result = transform(lines).join(u'\n');
    return trailing ? result + u'\n' : result;
}

}  // namespace

QString toggleCase(const QString& text) {
    return text == text.toUpper() ? text.toLower() : text.toUpper();
}

QString joinLines(const QString& text) {
    const QStringList lines = text.split(u'\n');
    QString result = lines.first();
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QString next = lines[i].trimmed();
        while (result.endsWith(u' ') || result.endsWith(u'\t')) {
            result.chop(1);
        }
        if (!next.isEmpty()) {
            result += (result.isEmpty() ? QString() : QStringLiteral(" ")) + next;
        }
    }
    return result;
}

QString sortLines(const QString& text, bool caseSensitive) {
    return mapLines(text, [caseSensitive](QStringList lines) {
        std::stable_sort(lines.begin(), lines.end(), [caseSensitive](const QString& left, const QString& right) {
            return left.compare(right, caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive) < 0;
        });
        return lines;
    });
}

namespace {

// 從 position 開始的一段連續數字或連續非數字 / The run of digits, or of non-digits, starting at position.
qsizetype runEnd(const QString& text, qsizetype position) {
    const bool digits = text.at(position).isDigit();
    qsizetype end = position;
    while (end < text.size() && text.at(end).isDigit() == digits) {
        ++end;
    }
    return end;
}

// 兩段數字依數值比較：去掉前導零後先比長度再逐字比，任意長度都不會溢位；同值時前導零少的在前。
// Compare two digit runs by value: without leading zeros, length first and then digit by digit, so any
// length works without overflow; equal values put the run with fewer leading zeros first.
int compareDigitRuns(QStringView left, QStringView right) {
    const auto significant = [](QStringView run) {
        qsizetype start = 0;
        while (start + 1 < run.size() && run.at(start) == u'0') {
            ++start;
        }
        return run.mid(start);
    };
    const QStringView a = significant(left);
    const QStringView b = significant(right);
    if (a.size() != b.size()) {
        return a.size() < b.size() ? -1 : 1;
    }
    if (const int order = a.compare(b); order != 0) {
        return order;
    }
    return left.size() == right.size() ? 0 : (left.size() < right.size() ? -1 : 1);
}

}  // namespace

int naturalCompare(const QString& left, const QString& right) {
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < left.size() && j < right.size()) {
        const qsizetype leftEnd = runEnd(left, i);
        const qsizetype rightEnd = runEnd(right, j);
        const QStringView a = QStringView(left).mid(i, leftEnd - i);
        const QStringView b = QStringView(right).mid(j, rightEnd - j);
        const bool bothDigits = a.front().isDigit() && b.front().isDigit();
        const int order = bothDigits ? compareDigitRuns(a, b) : a.compare(b, Qt::CaseInsensitive);
        if (order != 0) {
            return order;
        }
        i = leftEnd;
        j = rightEnd;
    }
    if (i < left.size() || j < right.size()) {
        return i < left.size() ? 1 : -1;
    }
    // 只差大小寫時用原文排，結果才穩定 / Lines that differ only in case fall back to the exact text, for a stable order.
    return left.compare(right);
}

QString sortLinesNaturally(const QString& text) {
    return mapLines(text, [](QStringList lines) {
        std::stable_sort(lines.begin(), lines.end(),
                         [](const QString& left, const QString& right) { return naturalCompare(left, right) < 0; });
        return lines;
    });
}

QString reverseLines(const QString& text) {
    return mapLines(text, [](QStringList lines) {
        std::reverse(lines.begin(), lines.end());
        return lines;
    });
}

QString removeDuplicateLines(const QString& text) {
    return mapLines(text, [](const QStringList& lines) {
        QSet<QString> seen;
        QStringList kept;
        for (const QString& line : lines) {
            if (!seen.contains(line)) {
                seen.insert(line);
                kept.append(line);
            }
        }
        return kept;
    });
}

QString removeBlankLines(const QString& text) {
    return mapLines(text, [](QStringList lines) {
        lines.removeIf([](const QString& line) { return line.trimmed().isEmpty(); });
        return lines;
    });
}

QString trimTrailingWhitespace(const QString& text) {
    return mapLines(text, [](QStringList lines) {
        for (QString& line : lines) {
            while (line.endsWith(u' ') || line.endsWith(u'\t')) {
                line.chop(1);
            }
        }
        return lines;
    });
}

QString indentationToSpaces(const QString& text, int tabWidth) {
    return mapLines(text, [tabWidth](QStringList lines) {
        for (QString& line : lines) {
            const QString lead = leadingWhitespace(line);
            int column = 0;
            for (const QChar ch : lead) {
                column = ch == u'\t' ? (column / tabWidth + 1) * tabWidth : column + 1;
            }
            line = QString(column, u' ') + line.mid(lead.size());
        }
        return lines;
    });
}

QString indentationToTabs(const QString& text, int tabWidth) {
    const QString spaced = indentationToSpaces(text, tabWidth);
    return mapLines(spaced, [tabWidth](QStringList lines) {
        for (QString& line : lines) {
            const qsizetype width = leadingWhitespace(line).size();
            line = QString(width / tabWidth, u'\t') + QString(width % tabWidth, u' ') + line.mid(width);
        }
        return lines;
    });
}

QStringList identifierWords(const QString& identifier) {
    // 在 _、-、空白，以及小寫→大寫、字母↔數字、縮寫結尾（HTTPServer → http server）處切開
    // Split at _, - and spaces, at lower→upper, letter↔digit, and at the end of an acronym (HTTPServer → http server).
    static const QRegularExpression boundary(
        QStringLiteral("[_\\-\\s]+|(?<=[a-z0-9])(?=[A-Z])|(?<=[A-Z])(?=[A-Z][a-z])|(?<=[A-Za-z])(?=[0-9])"));
    QStringList words = identifier.split(boundary, Qt::SkipEmptyParts);
    for (QString& word : words) {
        word = word.toLower();
    }
    return words;
}

QString toNamingStyle(const QString& identifier, NamingStyle style) {
    QStringList words = identifierWords(identifier);
    if (words.isEmpty()) {
        return identifier;
    }
    const auto capitalise = [](QString word) {
        word[0] = word[0].toUpper();
        return word;
    };
    switch (style) {
    case NamingStyle::Snake:
        return words.join(u'_');
    case NamingStyle::Kebab:
        return words.join(u'-');
    case NamingStyle::UpperSnake:
        return words.join(u'_').toUpper();
    case NamingStyle::Pascal:
    case NamingStyle::Camel:
        for (qsizetype i = style == NamingStyle::Camel ? 1 : 0; i < words.size(); ++i) {
            words[i] = capitalise(words[i]);
        }
        return words.join(QString());
    }
    return identifier;
}

QString base64Encode(const QString& text) {
    return QString::fromLatin1(text.toUtf8().toBase64());
}

std::optional<QString> base64Decode(const QString& text) {
    const QByteArray::FromBase64Result result =
        QByteArray::fromBase64Encoding(text.trimmed().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!result) {
        return std::nullopt;
    }
    return QString::fromUtf8(result.decoded);
}

QString urlEncode(const QString& text) {
    return QString::fromLatin1(QUrl::toPercentEncoding(text));
}

QString urlDecode(const QString& text) {
    QString plusAsSpace = text;
    plusAsSpace.replace(u'+', u' ');
    return QUrl::fromPercentEncoding(plusAsSpace.toUtf8());
}

QString htmlEscape(const QString& text) {
    return text.toHtmlEscaped().replace(u'\'', QStringLiteral("&#39;"));
}

QString htmlUnescape(const QString& text) {
    static const QRegularExpression entity(QStringLiteral("&(#x[0-9a-fA-F]+|#[0-9]+|amp|lt|gt|quot|apos|nbsp);"));
    QString result;
    qsizetype last = 0;
    for (QRegularExpressionMatchIterator it = entity.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        result += QStringView(text).mid(last, match.capturedStart() - last);
        const QString name = match.captured(1);
        if (name.startsWith(u'#')) {
            // 超出 Unicode、代理碼或 0 的數字參照不是字元，保留原文，免得插入 NUL 或半個代理對
            // A numeric reference beyond Unicode, to a surrogate or to 0 names no character: keep it as written
            // rather than insert a NUL or half a surrogate pair.
            bool ok = false;
            const bool hex = name.startsWith(QStringLiteral("#x"));
            const uint code = name.mid(hex ? 2 : 1).toUInt(&ok, hex ? kHexBase : kDecimalBase);
            if (ok && code != 0 && code <= static_cast<uint>(QChar::LastValidCodePoint) && !QChar::isSurrogate(code)) {
                result += QChar::fromUcs4(code);
            } else {
                result += match.capturedView();
            }
        } else {
            static const QHash<QString, QString> named = {{"amp", "&"}, {"lt", "<"}, {"gt", ">"},
                                                          {"quot", "\""}, {"apos", "'"}, {"nbsp", QStringLiteral("\u00a0")}};
            result += named.value(name);
        }
        last = match.capturedEnd();
    }
    return result + QStringView(text).mid(last);
}

QString jsonEscape(const QString& text) {
    QString result;
    result.reserve(text.size());
    for (const QChar ch : text) {
        switch (ch.unicode()) {
        case u'"': result += QStringLiteral("\\\""); break;
        case u'\\': result += QStringLiteral("\\\\"); break;
        case u'\n': result += QStringLiteral("\\n"); break;
        case u'\r': result += QStringLiteral("\\r"); break;
        case u'\t': result += QStringLiteral("\\t"); break;
        case u'\b': result += QStringLiteral("\\b"); break;
        case u'\f': result += QStringLiteral("\\f"); break;
        default:
            if (ch.unicode() < kFirstPrintable) {
                result += QStringLiteral("\\u%1").arg(static_cast<uint>(ch.unicode()), kUnicodeEscapeDigits, kHexBase, QChar(u'0'));
            } else {
                result += ch;
            }
        }
    }
    return result;
}

std::optional<QString> jsonUnescape(const QString& text) {
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] != u'\\') {
            result += text[i];
            continue;
        }
        if (++i >= text.size()) {
            return std::nullopt;
        }
        static const QHash<QChar, QChar> simple = {{u'"', u'"'}, {u'\\', u'\\'}, {u'/', u'/'}, {u'n', u'\n'},
                                                    {u'r', u'\r'}, {u't', u'\t'}, {u'b', u'\b'}, {u'f', u'\f'}};
        if (simple.contains(text[i])) {
            result += simple.value(text[i]);
        } else if (text[i] == u'u' && i + kUnicodeEscapeDigits < text.size()) {
            bool ok = false;
            result += QChar(static_cast<char16_t>(text.mid(i + 1, kUnicodeEscapeDigits).toUShort(&ok, kHexBase)));
            if (!ok) {
                return std::nullopt;
            }
            i += kUnicodeEscapeDigits;
        } else {
            return std::nullopt;
        }
    }
    return result;
}

std::optional<QString> convertNumberBase(const QString& literal, int base) {
    QString digits = literal.trimmed().remove(u'_');
    int from = kDecimalBase;
    const qsizetype prefixStart = digits.startsWith(u'-') || digits.startsWith(u'+') ? 1 : 0;
    const QString lower = digits.mid(prefixStart, 2).toLower();
    if (lower.startsWith(QStringLiteral("0x"))) {
        from = kHexBase;
    } else if (lower.startsWith(QStringLiteral("0b"))) {
        from = kBinaryBase;
    } else if (lower.startsWith(QStringLiteral("0o"))) {
        from = kOctalBase;
    }
    if (from != kDecimalBase) {
        digits.remove(prefixStart, 2);
        if (digits.size() == prefixStart || !digits.at(prefixStart).isLetterOrNumber()) {
            return std::nullopt;
        }
    }
    bool ok = false;
    const qlonglong value = digits.toLongLong(&ok, from);
    if (!ok) {
        return std::nullopt;
    }
    const QString prefix = base == kHexBase ? QStringLiteral("0x") : base == kBinaryBase ? QStringLiteral("0b")
                           : base == kOctalBase                       ? QStringLiteral("0o")
                                                                      : QString();
    const QString sign = value < 0 ? QStringLiteral("-") : QString();
    // 以無號數取絕對值：最小的 64 位元負數取負會溢位 / Negate as unsigned: negating the smallest qint64 overflows.
    const auto magnitude = value < 0 ? 0ULL - static_cast<qulonglong>(value) : static_cast<qulonglong>(value);
    return sign + prefix + QString::number(magnitude, base);
}

std::optional<NumberEdit> incrementNumberAt(const QString& line, int column, qint64 delta) {
    static const QRegularExpression number(QStringLiteral("-?\\d+"));
    for (QRegularExpressionMatchIterator it = number.globalMatch(line); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        if (column < match.capturedStart() || column > match.capturedEnd()) {
            continue;
        }
        bool ok = false;
        const qlonglong value = match.captured().toLongLong(&ok);
        if (!ok || (delta > 0 && value > std::numeric_limits<qint64>::max() - delta)
            || (delta < 0 && value < std::numeric_limits<qint64>::min() - delta)) {
            return std::nullopt;
        }
        // 保留前導零的寬度（007 → 008）/ Keep the width of leading zeros (007 → 008).
        const qsizetype width = match.captured().startsWith(u'-') ? 0 : match.capturedLength();
        const QString replacement = QStringLiteral("%1").arg(value + delta, static_cast<int>(width), kDecimalBase, QChar(u'0'));
        NumberEdit edit;
        edit.line = line.left(match.capturedStart()) + replacement + line.mid(match.capturedEnd());
        edit.start = static_cast<int>(match.capturedStart());
        edit.end = edit.start + static_cast<int>(replacement.size());
        return edit;
    }
    return std::nullopt;
}

QString alignByDelimiter(const QString& text, const QString& delimiter) {
    if (delimiter.isEmpty()) {
        return text;
    }
    return mapLines(text, [&delimiter](QStringList lines) {
        const auto beforeDelimiter = [&delimiter](const QString& line) {
            QString before = line.left(line.indexOf(delimiter));
            while (before.endsWith(u' ') || before.endsWith(u'\t')) {
                before.chop(1);
            }
            return before;
        };
        qsizetype column = 0;
        for (const QString& line : lines) {
            if (line.contains(delimiter)) {
                column = std::max(column, beforeDelimiter(line).size());
            }
        }
        for (QString& line : lines) {
            const qsizetype at = line.indexOf(delimiter);
            if (at >= 0) {
                line = beforeDelimiter(line).leftJustified(column) + u' ' + delimiter + u' '
                       + line.mid(at + delimiter.size()).trimmed();
            }
        }
        return lines;
    });
}

TextStatistics statistics(const QString& text) {
    TextStatistics result;
    result.characters = static_cast<int>(text.size() - text.count(u'\n'));
    result.lines = text.isEmpty() ? 0 : static_cast<int>(text.count(u'\n')) + (text.endsWith(u'\n') ? 0 : 1);
    bool inWord = false;
    for (const QChar ch : text) {
        if (!ch.isSpace()) {
            ++result.nonSpaceCharacters;
        }
        if (ch.isSpace()) {
            inWord = false;
        } else if (!inWord) {
            inWord = true;
            ++result.words;
        }
    }
    return result;
}

}  // namespace je::text
