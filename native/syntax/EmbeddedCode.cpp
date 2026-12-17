#include "syntax/EmbeddedCode.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringTokenizer>

namespace je {

namespace {

constexpr int kShortHex = 2;
constexpr int kUnicode = 4;
constexpr int kLongUnicode = 8;
constexpr int kMaxOctalDigits = 3;

QString tr(const char* text) {
    return QCoreApplication::translate("EmbeddedCode", text);
}

QString validationError(const QString& language, const QString& text) {
    if (text.size() > EmbeddedCode::kMaxChars) {
        return tr("This fragment is too large to edit here.");
    }
    if (language == "json") {
        QJsonParseError parse;
        const auto json = QJsonDocument::fromJson('[' + text.toUtf8() + ']', &parse);
        if (parse.error != QJsonParseError::NoError) {
            return tr("Invalid JSON: %1").arg(parse.errorString());
        }
        if (json.array().size() != 1) {
            return tr("Enter one JSON value.");
        }
    } else if (language == "regex") {
        const QRegularExpression pattern(text);
        if (!pattern.isValid()) {
            return tr("Invalid regular expression: %1").arg(pattern.errorString());
        }
    }
    return {};
}

bool canQuoteRaw(const QString& text, const QString& delimiter) {
    if (delimiter.size() == 1 && text.contains(u'\n')) {
        return false;
    }
    const QString complete = text + delimiter;
    for (qsizetype i = 0; i < complete.size(); ++i) {
        if (complete[i] == u'\\') {
            ++i;
        } else if (QStringView(complete).sliced(i).startsWith(delimiter)) {
            return i == text.size();
        }
    }
    return false;
}

QString quotePython(const QString& text, const QString& delimiter) {
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        const bool close = c == delimiter.front()
                           && (i + 1 == text.size() || QStringView(text).first(i + 1).endsWith(delimiter));
        if (c == u'\\' || close) {
            result += u'\\';
            result += c;
        } else if (c == u'\n') {
            result += delimiter.size() == 1 ? QStringLiteral("\\n") : QStringLiteral("\n");
        } else if (c.category() == QChar::Other_Control) {
            result += QStringLiteral("\\x%1").arg(static_cast<int>(c.unicode()), kShortHex, 16, QChar(u'0'));
        } else {
            result += c;
        }
    }
    return result;
}

bool numericEscape(QStringView input, int* position, QString* output) {
    const auto prefix = input[*position];
    const bool octal = prefix >= u'0' && prefix <= u'7';
    const int digits = prefix == u'x' ? kShortHex : prefix == u'u' ? kUnicode : kLongUnicode;
    if (!octal && input.size() - *position - 1 < digits) {
        return false;
    }
    const int start = *position + (octal ? 0 : 1);
    int count = 0;
    if (octal) {
        while (count < kMaxOctalDigits && start + count < input.size() && input[start + count] >= u'0'
               && input[start + count] <= u'7') {
            ++count;
        }
    } else {
        count = digits;
    }
    bool ok = false;
    const auto point = input.sliced(start, count).toUInt(&ok, octal ? 8 : 16);
    if (!ok || point > QChar::LastValidCodePoint || QChar::isSurrogate(point)) {
        return false;
    }
    *position = start + count - 1;
    output->append(QChar::fromUcs4(point));
    return true;
}

bool readEscape(QStringView input, int* position, QString* output) {
    constexpr auto keys = QStringView(u"\\'\"abfnrtv");
    constexpr auto values = QStringView(u"\\'\"\a\b\f\n\r\t\v");
    if (++*position >= input.size()) {
        return false;
    }
    const auto c = input[*position];
    const auto key = keys.indexOf(c);
    if (key >= 0) {
        output->append(values[key]);
    } else if (c == u'x' || c == u'u' || c == u'U' || (c >= u'0' && c <= u'7')) {
        return numericEscape(input, position, output);
    } else if (c == u'N') {
        // 不猜 Unicode 字元名稱，避免編輯時把名稱變成字面文字。
        // Leave named Unicode escapes alone rather than changing their meaning on edit.
        return false;
    } else if (c != u'\n') {
        --*position;
        output->append(u'\\');
    }
    return true;
}

}  // namespace

DecodedString decodePythonString(QStringView source) {
    DecodedString decoded;
    decoded.offsets.reserve(source.size() + 1);
    decoded.text.reserve(source.size());
    for (int i = 0; i < source.size(); ++i) {
        const int start = i;
        if (source[i] != u'\\') {
            decoded.text += source[i];
        } else if (!readEscape(source, &i, &decoded.text)) {
            return {};
        }
        while (decoded.offsets.size() < decoded.text.size()) {
            decoded.offsets.append(start);
        }
    }
    decoded.offsets.append(static_cast<int>(source.size()));
    return decoded;
}

EmbeddedEdit encodeFragment(const EmbeddedCode& fragment, const QString& text) {
    const auto error = validationError(fragment.language, text);
    if (!error.isEmpty()) {
        return {{}, error};
    }
    if (fragment.host == EmbeddedCode::Host::Fence) {
        for (const auto line : QStringTokenizer(text, u'\n')) {
            const auto body = line.trimmed();
            if (!line.startsWith(u"    ") && !line.startsWith(u'\t') && body.startsWith(fragment.delimiter)
                && body.count(fragment.delimiter.front()) == body.size()) {
                return {{}, tr("A line would close the Markdown code block.")};
            }
        }
        return {text.isEmpty() || text.endsWith(u'\n') ? text : text + u'\n', {}};
    }
    if (fragment.host == EmbeddedCode::Host::RawPython) {
        if (!canQuoteRaw(text, fragment.delimiter)) {
            return {{}, tr("This text would break the Python raw string.")};
        }
        return {text, {}};
    }
    return {quotePython(text, fragment.delimiter), {}};
}

}  // namespace je
