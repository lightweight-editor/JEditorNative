#include "core/TextEncodings.h"

#include <QStringDecoder>
#include <QStringEncoder>

namespace je {

namespace {

const QByteArray kUtf8Bom("\xEF\xBB\xBF");
const QByteArray kUtf16LeBom("\xFF\xFE");
const QByteArray kUtf16BeBom("\xFE\xFF");

QString codecName(const QString& name) {
    return name == QLatin1StringView(kUtf8BomName) ? QStringLiteral("UTF-8") : name;
}

}  // namespace

QList<EncodingChoice> encodingChoices() {
    return {
        {QStringLiteral("UTF-8"), QStringLiteral("UTF-8")},
        {QStringLiteral("UTF-8 with BOM"), QLatin1StringView(kUtf8BomName)},
        {QStringLiteral("UTF-16 LE"), QStringLiteral("UTF-16LE")},
        {QStringLiteral("UTF-16 BE"), QStringLiteral("UTF-16BE")},
        {QStringLiteral("Big5 (Traditional Chinese)"), QStringLiteral("Big5")},
        {QStringLiteral("GB18030 (Simplified Chinese)"), QStringLiteral("GB18030")},
        {QStringLiteral("GBK"), QStringLiteral("GBK")},
        {QStringLiteral("Shift_JIS (Japanese)"), QStringLiteral("Shift_JIS")},
        {QStringLiteral("EUC-KR (Korean)"), QStringLiteral("EUC-KR")},
        {QStringLiteral("Windows-1252"), QStringLiteral("windows-1252")},
        {QStringLiteral("ISO-8859-1 (Latin-1)"), QStringLiteral("ISO-8859-1")},
        {QStringLiteral("System"), QStringLiteral("System")},
    };
}

bool isEncodingAvailable(const QString& name) {
    if (name == QStringLiteral("System")) {
        return true;
    }
    return QStringDecoder(codecName(name).toLatin1().constData()).isValid();
}

std::optional<QString> decodeText(const QByteArray& bytes, const QString& name) {
    QByteArray body = bytes;
    // 只去掉這個編碼自己的 BOM：Big5、windows-1252 等檔案開頭的 FF FE 是真正的文字，不能被當成 UTF-16 BOM 丟掉
    // Strip only this encoding's own BOM: a leading FF FE in Big5, windows-1252 and the like is real text, not a
    // UTF-16 BOM.
    const QString codec = codecName(name);
    if (codec.startsWith(QStringLiteral("UTF-8")) && body.startsWith(kUtf8Bom)) {
        body.remove(0, kUtf8Bom.size());
    } else if (codec.startsWith(QStringLiteral("UTF-16")) && (body.startsWith(kUtf16LeBom) || body.startsWith(kUtf16BeBom))) {
        body.remove(0, kUtf16LeBom.size());
    }
    QStringDecoder decoder = name == QStringLiteral("System") ? QStringDecoder(QStringDecoder::System)
                                                              : QStringDecoder(codecName(name).toLatin1().constData());
    if (!decoder.isValid()) {
        return std::nullopt;
    }
    return decoder.decode(body);
}

std::optional<QByteArray> encodeText(const QString& text, const QString& name) {
    QStringEncoder encoder = name == QStringLiteral("System") ? QStringEncoder(QStringEncoder::System)
                                                              : QStringEncoder(codecName(name).toLatin1().constData());
    if (!encoder.isValid()) {
        return std::nullopt;
    }
    QByteArray bytes = encoder.encode(text);
    // 有字元這個編碼表示不了：不要默默換成問號 / Some character has no form in this encoding: never turn it into '?'.
    if (encoder.hasError()) {
        return std::nullopt;
    }
    // UTF-16 一律寫 BOM，別的程式才認得出位元組順序 / UTF-16 always gets a BOM so other programs know the byte order.
    if (name == QLatin1StringView(kUtf8BomName)) {
        bytes.prepend(kUtf8Bom);
    } else if (name == QStringLiteral("UTF-16LE")) {
        bytes.prepend(kUtf16LeBom);
    } else if (name == QStringLiteral("UTF-16BE")) {
        bytes.prepend(kUtf16BeBom);
    }
    return bytes;
}

QString detectEncoding(const QByteArray& bytes) {
    if (bytes.startsWith(kUtf8Bom)) {
        return QLatin1StringView(kUtf8BomName);
    }
    if (bytes.startsWith(kUtf16LeBom)) {
        return QStringLiteral("UTF-16LE");
    }
    if (bytes.startsWith(kUtf16BeBom)) {
        return QStringLiteral("UTF-16BE");
    }
    QStringDecoder utf8(QStringDecoder::Utf8);
    // decode 回傳的是延後計算的結果，要轉成 QString 才真的解碼 / decode is lazy until converted to QString.
    const QString decoded = utf8.decode(bytes);
    Q_UNUSED(decoded)
    return utf8.hasError() ? QStringLiteral("System") : QStringLiteral("UTF-8");
}

QString lineSeparatorName(const QString& separator) {
    if (separator == QStringLiteral("\r\n")) {
        return QStringLiteral("CRLF");
    }
    return separator == QStringLiteral("\r") ? QStringLiteral("CR") : QStringLiteral("LF");
}

QString lineSeparatorFromName(const QString& name) {
    if (name == QStringLiteral("CRLF")) {
        return QStringLiteral("\r\n");
    }
    return name == QStringLiteral("CR") ? QStringLiteral("\r") : QStringLiteral("\n");
}

}  // namespace je
