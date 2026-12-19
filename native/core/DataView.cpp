#include "core/DataView.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace je {

namespace {

constexpr int kProtocol = 1;
constexpr qsizetype kMaxTextChars = 1000;
constexpr qsizetype kMaxColumns = 1000;
constexpr qsizetype kMaxRows = 10000;
constexpr qsizetype kMaxDimensions = 64;
constexpr qsizetype kMaxNumberDigits = 18;
constexpr qint64 kMaxFileBytes = 32 * 1024 * 1024;
constexpr int kMaxPrecision = 17;
constexpr int kDefaultPrecision = 6;
constexpr int kHexBase = 16;
constexpr int kByteDigits = 2;
constexpr int kShortDigits = 4;
constexpr int kLongDigits = 8;
constexpr char32_t kFirstPrintable = 0x20;
constexpr char32_t kLastAscii = 0x7f;
constexpr char32_t kLastByte = 0xff;
constexpr char32_t kLastShort = 0xffff;
// 2^53：再大的整數 double 存不準；2^63 是 qint64 的範圍 / 2^53: above it a double no longer holds every
// integer; 2^63 is qint64's range.
constexpr double kExactInteger = 9007199254740992.0;
constexpr double kInt64Range = 9223372036854775808.0;
// Python 的 repr 在這個範圍外改用科學記號 / Python's repr switches to scientific notation outside this range.
constexpr double kSmallFloat = 1e-4;
constexpr double kLargeFloat = 1e16;
// 整欄都是同一個值時放在色階中間 / A column of one value sits in the middle of the scale.
constexpr double kMiddle = 0.5;
constexpr char kJsonSuffix[] = ".json";
constexpr char kHelperName[] = "_jeditor_data_view";

QString clipped(const QJsonValue& value) {
    return value.toString().left(kMaxTextChars);
}

std::optional<QList<qint64>> integerList(const QJsonValue& value, qsizetype limit) {
    if (!value.isArray() || value.toArray().size() > limit) {
        return std::nullopt;
    }
    QList<qint64> numbers;
    for (const QJsonValue& entry : value.toArray()) {
        const qint64 number = entry.toInteger(-1);
        if (number < 0) {
            return std::nullopt;
        }
        numbers.append(number);
    }
    return numbers;
}

DataColumn parseColumn(const QJsonObject& object) {
    DataColumn column;
    column.name = clipped(object.value(QLatin1String("name")));
    column.dtype = clipped(object.value(QLatin1String("dtype")));
    const QString kind = object.value(QLatin1String("kind")).toString();
    column.kind = kind.size() == 1 ? kind.front() : QChar(u'O');
    const QJsonValue minimum = object.value(QLatin1String("min"));
    const QJsonValue maximum = object.value(QLatin1String("max"));
    if (minimum.isDouble() && maximum.isDouble() && std::isfinite(minimum.toDouble()) && std::isfinite(maximum.toDouble())) {
        column.hasRange = true;
        column.minimum = std::min(minimum.toDouble(), maximum.toDouble());
        column.maximum = std::max(minimum.toDouble(), maximum.toDouble());
    }
    return column;
}

DataCell parseCell(const QJsonValue& value) {
    if (value.isDouble() && std::isfinite(value.toDouble())) {
        return DataCell{{}, value.toDouble(), true};
    }
    if (value.isBool()) {
        return DataCell{value.toBool() ? QStringLiteral("True") : QStringLiteral("False"), 0.0, false};
    }
    return DataCell{clipped(value), 0.0, false};
}

bool parseColumns(const QJsonObject& object, DataWindow& window) {
    const QJsonValue columns = object.value(QLatin1String("columns"));
    if (columns.isUndefined()) {
        return true;
    }
    if (!columns.isArray() || columns.toArray().size() > kMaxColumns) {
        return false;
    }
    window.hasColumns = true;
    for (const QJsonValue& entry : columns.toArray()) {
        window.columns.append(parseColumn(entry.toObject()));
    }
    return true;
}

bool parseRows(const QJsonObject& object, DataWindow& window) {
    const QJsonArray index = object.value(QLatin1String("index")).toArray();
    const QJsonArray data = object.value(QLatin1String("data")).toArray();
    if (index.size() != data.size() || index.size() > kMaxRows) {
        return false;
    }
    window.rows.reserve(data.size());
    for (qsizetype row = 0; row < data.size(); ++row) {
        const QJsonArray cells = data.at(row).toArray();
        if (cells.size() > kMaxColumns) {
            return false;
        }
        QList<DataCell> parsed;
        parsed.reserve(cells.size());
        for (const QJsonValue& cell : cells) {
            parsed.append(parseCell(cell));
        }
        window.index.append(clipped(index.at(row)));
        window.rows.append(std::move(parsed));
    }
    return true;
}

bool parseBody(const QJsonObject& object, DataWindow& window) {
    const std::optional<QList<qint64>> shape = integerList(object.value(QLatin1String("shape")), 2);
    std::optional<QList<qint64>> dimensions = integerList(object.value(QLatin1String("dims")), kMaxDimensions);
    std::optional<QList<qint64>> slice = integerList(object.value(QLatin1String("slice")), kMaxDimensions);
    window.rowStart = object.value(QLatin1String("rowStart")).toInteger(-1);
    window.columnStart = object.value(QLatin1String("columnStart")).toInteger(-1);
    if (!shape || shape->size() != 2 || !dimensions || !slice || window.rowStart < 0 || window.columnStart < 0) {
        return false;
    }
    window.rowCount = shape->at(0);
    window.columnCount = shape->at(1);
    window.dimensions = std::move(*dimensions);
    window.slice = std::move(*slice);
    window.kind = clipped(object.value(QLatin1String("kind")));
    window.type = clipped(object.value(QLatin1String("type")));
    return parseColumns(object, window) && parseRows(object, window);
}

QByteArray readSmallFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes) {
        return {};
    }
    return file.readAll();
}

bool isAnswerName(const QString& fileName) {
    const QLatin1StringView head(data_view::kAnswerPrefix);
    const QLatin1StringView tail(kJsonSuffix);
    if (!fileName.startsWith(head) || !fileName.endsWith(tail)) {
        return false;
    }
    const QString digits = fileName.mid(head.size(), fileName.size() - head.size() - tail.size());
    const bool allDigits = std::all_of(digits.cbegin(), digits.cend(), [](QChar c) { return c >= u'0' && c <= u'9'; });
    return !digits.isEmpty() && digits.size() <= kMaxNumberDigits && allDigits;
}

/// 讀一個跳脫序列，index 停在它的最後一個字元 / Read one escape sequence, leaving index on its last character.
bool appendEscape(const QString& text, qsizetype& index, qsizetype end, QString& out) {
    const QChar kind = text.at(index);
    int digits = 0;
    switch (kind.unicode()) {
    case u'\\': case u'\'': case u'"': out += kind; return true;
    case u'n': out += u'\n'; return true;
    case u't': out += u'\t'; return true;
    case u'r': out += u'\r'; return true;
    case u'x': digits = kByteDigits; break;
    case u'u': digits = kShortDigits; break;
    case u'U': digits = kLongDigits; break;
    default: return false;
    }
    if (index + digits >= end) {
        return false;
    }
    bool ok = false;
    const uint code = text.mid(index + 1, digits).toUInt(&ok, kHexBase);
    if (!ok || code > QChar::LastValidCodePoint) {
        return false;
    }
    const char32_t point = code;
    out += QString::fromUcs4(&point, 1);
    index += digits;
    return true;
}

/// 解析 %[.精度]型別，index 停在型別字母 / Parse %[.precision]type, leaving index on the type letter.
bool parseSpec(const QString& text, qsizetype& index, NumberFormat& format) {
    qsizetype at = index + 1;
    if (at < text.size() && text.at(at) == u'.') {
        const qsizetype first = ++at;
        while (at < text.size() && text.at(at).isDigit() && at - first < 2) {
            ++at;
        }
        format.precision = at == first ? 0 : text.mid(first, at - first).toInt();
        if (format.precision > kMaxPrecision) {
            return false;
        }
    }
    if (at >= text.size() || !QStringLiteral("fFeEgGd").contains(text.at(at))) {
        return false;
    }
    // F 只在 inf 與 nan 和 f 不同，而那些格子本來就是文字 / F differs from f only for inf and nan, which
    // arrive as text anyway.
    format.type = text.at(at) == u'F' ? 'f' : text.at(at).toLatin1();
    index = at;
    return true;
}

QString integerText(double value) {
    return QString::number(static_cast<qint64>(value));
}

/// 和 Python 的 repr(float) 一樣：最短的十進位，太大或太小才用科學記號。
/// Like Python's repr(float): the shortest decimal, scientific only when very large or small.
QString pythonFloatText(double value) {
    const double magnitude = std::abs(value);
    if (magnitude != 0.0 && (magnitude < kSmallFloat || magnitude >= kLargeFloat)) {
        return QString::number(value, 'e', QLocale::FloatingPointShortest);
    }
    QString text = QString::number(value, 'f', QLocale::FloatingPointShortest);
    if (!text.contains(u'.')) {
        text += QStringLiteral(".0");
    }
    return text;
}

QString formatNumber(double value, const NumberFormat& format) {
    if (format.type == 'd') {
        const double whole = std::trunc(value);
        return std::abs(whole) < kInt64Range ? integerText(whole) : QString::number(whole, 'f', 0);
    }
    const int precision = format.precision >= 0 ? format.precision : kDefaultPrecision;
    return QString::number(value, format.type, precision);
}

}  // namespace

std::optional<DataWindow> parseDataWindow(const QByteArray& json) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject object = document.object();
    if (object.value(QLatin1String("protocol")).toInt() != kProtocol) {
        return std::nullopt;
    }
    DataWindow window;
    window.id = object.value(QLatin1String("id")).toInteger(-1);
    if (object.contains(QLatin1String("error"))) {
        window.error = clipped(object.value(QLatin1String("error")));
        return window.error.isEmpty() ? std::nullopt : std::optional<DataWindow>(std::move(window));
    }
    if (!parseBody(object, window)) {
        return std::nullopt;
    }
    return window;
}

QJsonObject dataRequestObject(const DataRequest& request) {
    QJsonArray slice;
    for (const qint64 index : request.slice) {
        slice.append(index);
    }
    QJsonObject object{{QStringLiteral("rows"), QJsonArray{request.rowStart, request.rowCount}},
                       {QStringLiteral("columns"), QJsonArray{request.columnStart, request.columnCount}},
                       {QStringLiteral("slice"), slice},
                       {QStringLiteral("header"), request.header}};
    if (request.maxChars > 0) {
        object.insert(QStringLiteral("maxChars"), request.maxChars);
    }
    return object;
}

QByteArray consoleDataRequest(qint64 id, const ConsoleVariablePath& path, const DataRequest& request) {
    QJsonArray steps{path.name};
    for (const int index : path.indexes) {
        steps.append(index);
    }
    QJsonObject object = dataRequestObject(request);
    object.insert(QStringLiteral("id"), id);
    object.insert(QStringLiteral("kind"), QStringLiteral("data"));
    object.insert(QStringLiteral("path"), steps);
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QList<DataWindow> readDataAnswers(const QString& folder) {
    QList<DataWindow> answers;
    const QDir directory(folder);
    const QString pattern = QLatin1StringView(data_view::kAnswerPrefix) + QStringLiteral("*") + QLatin1StringView(kJsonSuffix);
    for (const QString& name : directory.entryList({pattern}, QDir::Files, QDir::Name)) {
        if (!isAnswerName(name)) {
            continue;
        }
        if (std::optional<DataWindow> window = parseDataWindow(readSmallFile(directory.filePath(name)))) {
            answers.append(std::move(*window));
        }
        QFile::remove(directory.filePath(name));
    }
    return answers;
}

QString debuggerDataExpression(const QString& target, const DataRequest& request) {
    // 橋接以 base64 嵌進運算式，遠端（SSH、Docker）的除錯對象也能用；exec 的字典用完即丟。
    // The bridge is embedded as base64 so a remote (SSH, Docker) debuggee works too; the dictionary exec
    // runs in is dropped afterwards.
    static const QString encoded = QString::fromLatin1(consoleBridgeScript().toBase64());
    const QString json = QString::fromUtf8(QJsonDocument(dataRequestObject(request)).toJson(QJsonDocument::Compact));
    // target 在 lambda 外面求值：lambda 裡看不到框架的區域變數 / target is evaluated outside the lambda,
    // which cannot see the frame's locals.
    return QStringLiteral("(lambda ns, value: (exec(__import__('base64').b64decode('%1'), ns), "
                          "ns['data_window_json'](value, %2))[1])({'__name__': '%3'}, (%4))")
        .arg(encoded, pythonStringLiteral(json), QLatin1StringView(kHelperName), target);
}

QString pythonStringLiteral(const QString& text) {
    QString out(QChar(u'\''));
    for (const char32_t point : text.toUcs4()) {
        if (point == U'\\' || point == U'\'') {
            out += u'\\';
            out += QChar(static_cast<char16_t>(point));
        } else if (point >= kFirstPrintable && point < kLastAscii) {
            out += QChar(static_cast<char16_t>(point));
        } else if (point <= kLastByte) {
            out += QStringLiteral("\\x%1").arg(static_cast<uint>(point), kByteDigits, kHexBase, QChar(u'0'));
        } else if (point <= kLastShort) {
            out += QStringLiteral("\\u%1").arg(static_cast<uint>(point), kShortDigits, kHexBase, QChar(u'0'));
        } else {
            out += QStringLiteral("\\U%1").arg(static_cast<uint>(point), kLongDigits, kHexBase, QChar(u'0'));
        }
    }
    out += u'\'';
    return out;
}

std::optional<QString> parsePythonStringLiteral(const QString& literal) {
    const QString text = literal.trimmed();
    if (text.size() < 2 || (text.front() != u'\'' && text.front() != u'"') || text.back() != text.front()) {
        return std::nullopt;
    }
    const QChar quote = text.front();
    const qsizetype end = text.size() - 1;
    QString out;
    out.reserve(end);
    for (qsizetype index = 1; index < end; ++index) {
        const QChar c = text.at(index);
        if (c == quote) {
            // 除錯器把太長的字串切成 '前段'...'後段' / A debugger cuts a long string into 'head'...'tail'.
            return std::nullopt;
        }
        if (c != u'\\') {
            out += c;
        } else if (++index >= end || !appendEscape(text, index, end, out)) {
            return std::nullopt;
        }
    }
    return out;
}

bool isDataViewType(const QString& typeName, const QString& valuePreview) {
    static const QSet<QString> tables{QStringLiteral("DataFrame"), QStringLiteral("Series"), QStringLiteral("ndarray"),
                                      QStringLiteral("matrix"), QStringLiteral("MaskedArray"), QStringLiteral("memmap")};
    if (tables.contains(typeName)) {
        return true;
    }
    if (typeName != QLatin1String("list") && typeName != QLatin1String("tuple")) {
        return false;
    }
    // 只有巢狀的串列才像表格 / Only a nested list looks like a table.
    const QString start = valuePreview.trimmed().left(2);
    return start.size() == 2 && (start.front() == u'[' || start.front() == u'(') && (start.back() == u'[' || start.back() == u'(');
}

std::optional<DataWindow> parseDebuggerDataResult(const QString& result) {
    const std::optional<QString> text = parsePythonStringLiteral(result);
    return text ? parseDataWindow(text->toUtf8()) : std::nullopt;
}

DataWindow dataErrorWindow(const QString& message) {
    DataWindow window;
    window.error = message;
    return window;
}

bool isDataFrameType(const QString& typeName) {
    return typeName == QLatin1String("DataFrame") || typeName == QLatin1String("Series");
}

std::optional<NumberFormat> parseNumberFormat(const QString& text) {
    NumberFormat format;
    bool found = false;
    QString* side = &format.prefix;
    for (qsizetype index = 0; index < text.size(); ++index) {
        const QChar c = text.at(index);
        if (c != u'%') {
            side->append(c);
        } else if (index + 1 < text.size() && text.at(index + 1) == u'%') {
            side->append(c);
            ++index;
        } else if (found || !parseSpec(text, index, format)) {
            return std::nullopt;
        } else {
            found = true;
            side = &format.suffix;
        }
    }
    return found ? std::optional<NumberFormat>(format) : std::nullopt;
}

QString formatDataCell(const DataCell& cell, const DataColumn& column, const std::optional<NumberFormat>& format) {
    if (!cell.isNumber) {
        return cell.text;
    }
    const double value = cell.number;
    const bool integral = std::trunc(value) == value && std::abs(value) <= kExactInteger;
    // 整數欄或物件欄裡的整數不帶小數點；格式只套在浮點數上，和 PyCharm 一樣。
    // Integers in integer or object columns get no decimal point; the format applies to floats only, as in PyCharm.
    if (integral && column.kind != u'f') {
        return integerText(value);
    }
    if (!format) {
        return pythonFloatText(value);
    }
    return format->prefix + formatNumber(value, *format) + format->suffix;
}

double heatFraction(const DataCell& cell, const DataColumn& column) {
    if (!cell.isNumber || !column.isNumeric() || !column.hasRange) {
        return -1.0;
    }
    const double span = column.maximum - column.minimum;
    if (span <= 0.0) {
        return kMiddle;
    }
    return std::clamp((cell.number - column.minimum) / span, 0.0, 1.0);
}

}  // namespace je
