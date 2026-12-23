#include "core/ColorScheme.h"

#include "core/PluginFiles.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamReader>

namespace je {

namespace {

constexpr std::size_t kColorCount = static_cast<std::size_t>(SchemeColor::Count);
constexpr std::size_t kTokenCount = static_cast<std::size_t>(kSchemeTokenCount);
constexpr int kHexDigits = 6;
constexpr int kHexBase = 16;
constexpr quint32 kRgbMask = 0xFFFFFFu;
constexpr int kFontBold = 1;
constexpr int kFontItalic = 2;
// 背景亮度低於這個值就算深色配色（0–255）/ A background darker than this counts as a dark scheme (0–255).
constexpr int kDarkLuminance = 128;

// 內建配色的原始資料：字串好讀也好和 PyCharm 的值對照 / Raw built-in data: strings read easily against PyCharm's values.
struct TokenLiteral {
    const char* foreground;
    int fontType;
};

struct SchemeLiteral {
    const char* id;
    const char* name;
    bool dark;
    std::array<const char*, kColorCount> colors;
    std::array<TokenLiteral, kTokenCount> tokens;
};

// 顏色順序：背景、前景、目前行、選取、行號、目前行號、行號區背景、配對括號、搜尋結果、錯誤、警告、提示、
// 中斷點、執行行、新增、修改、刪除、主控台背景。語法順序同 TokenStyle：None、Keyword、String、Escape、
// Comment、Number、Function、FunctionBuiltin、Decorator、Constant、ConstantBuiltin、Type、Property、
// Operator、VariableBuiltin、Variable、Punctuation、Parameter（省略時用前景色）。
// PyCharm 的六組數值取自它內建的配色檔（解析 parent_scheme 之後）。
// Colour order: background, foreground, current line, selection, line number, current line number,
// gutter, matching bracket, search hit, error, warning, info, breakpoint, execution line, added,
// modified, deleted, console background. Token order follows TokenStyle. The six PyCharm schemes
// carry the values of PyCharm's own bundled schemes, resolved through their parent_scheme.
const SchemeLiteral kBuiltins[] = {
    {"islands-dark", "Islands Dark", true,
     {"191a1c", "bcbec4", "1f2024", "214283", "4b5059", "a1a3ab", "191a1c", "43454a", "2d543f", "fa6675", "f2c55c",
      "6a9fd8", "db5c5c", "2a5091", "549159", "375fad", "868a91", "191a1c"},
     {{{nullptr, 0}, {"cf8e6d", 0}, {"6aab73", 0}, {"cf8e6d", 0}, {"7a7e85", 0}, {"2aacb8", 0}, {"56a8f5", 0},
       {"8888c6", 0}, {"b3ae60", 0}, {"c77dbb", 2}, {"cf8e6d", 0}, {nullptr, 0}, {"c77dbb", 0}, {"bcbec4", 0},
       {"94558d", 0}, {nullptr, 0}, {"bcbec4", 0}}}},
    {"dark", "Dark", true,
     {"1e1f22", "bcbec4", "26282e", "214283", "4b5059", "a1a3ab", "1e1f22", "43454a", "2d543f", "fa6675", "f2c55c",
      "6a9fd8", "db5c5c", "2a5091", "549159", "375fad", "868a91", "1e1f22"},
     {{{nullptr, 0}, {"cf8e6d", 0}, {"6aab73", 0}, {"cf8e6d", 0}, {"7a7e85", 0}, {"2aacb8", 0}, {"56a8f5", 0},
       {"8888c6", 0}, {"b3ae60", 0}, {"c77dbb", 2}, {"cf8e6d", 0}, {nullptr, 0}, {"c77dbb", 0}, {"bcbec4", 0},
       {"94558d", 0}, {nullptr, 0}, {"bcbec4", 0}}}},
    {"darcula", "Darcula", true,
     {"2b2b2b", "a9b7c6", "323232", "214283", "606366", "a4a3a3", "313335", "3b514d", "155221", "bc3f3c", "be9117",
      "6a9fd8", "db5c5c", "2d6099", "384c38", "374752", "656e76", "2b2b2b"},
     {{{nullptr, 0}, {"cc7832", 0}, {"6a8759", 0}, {"cc7832", 0}, {"808080", 0}, {"6897bb", 0}, {"ffc66d", 0},
       {"8888c6", 0}, {"bbb529", 0}, {"9876aa", 2}, {"cc7832", 0}, {nullptr, 0}, {"9876aa", 0}, {nullptr, 0},
       {"94558d", 0}, {nullptr, 0}, {"cc7832", 0}}}},
    {"high-contrast", "High Contrast", true,
     {"000000", "ebebeb", "000066", "006280", "999999", "ffffff", "000000", "3333ff", "006112", "ff0d25", "ffb300",
      "1aebff", "ff4040", "002673", "009924", "1aabff", "ffa14f", "000000"},
     {{{nullptr, 0}, {"ed864a", 0}, {"54b33e", 0}, {"ed864a", 0}, {"7ec3e6", 0}, {"33ccff", 1}, {"ffcf40", 0},
       {"8888c6", 0}, {"a9b837", 0}, {"ed94ff", 2}, {"ed864a", 0}, {nullptr, 0}, {"ed94ff", 0}, {nullptr, 0},
       {"d98ff0", 0}, {nullptr, 0}, {"ed864a", 1}}}},
    {"light", "Light", false,
     {"ffffff", "080808", "f5f8fe", "a6d2ff", "aeb3c2", "767a8a", "ffffff", "93d9d9", "ccccff", "ff0000", "f2bf57",
      "4078c0", "e55765", "c6d9f8", "7fc784", "88adf7", "767a8a", "ffffff"},
     {{{nullptr, 0}, {"0033b3", 0}, {"067d17", 0}, {"0037a6", 0}, {"8c8c8c", 2}, {"1750eb", 0}, {"00627a", 0},
       {"000080", 0}, {"9e880d", 0}, {"871094", 2}, {"0033b3", 0}, {nullptr, 0}, {"871094", 0}, {nullptr, 0},
       {"94558d", 0}, {nullptr, 0}, {nullptr, 0}}}},
    {"intellij-light", "IntelliJ Light", false,
     {"ffffff", "080808", "fcfaed", "a6d2ff", "adadad", "767a8a", "f2f2f2", "93d9d9", "ccccff", "ff0000", "ebc700",
      "4078c0", "e55765", "c6d9f8", "c9dec1", "c3d6e8", "9f9f9f", "ffffff"},
     {{{nullptr, 0}, {"0033b3", 0}, {"067d17", 0}, {"0037a6", 0}, {"8c8c8c", 2}, {"1750eb", 0}, {"00627a", 0},
       {"000080", 0}, {"9e880d", 0}, {"871094", 2}, {"0033b3", 0}, {nullptr, 0}, {"871094", 0}, {nullptr, 0},
       {"94558d", 0}, {nullptr, 0}, {nullptr, 0}}}},
    {"monokai", "Monokai", true,
     {"272822", "f8f8f2", "3e3d32", "49483e", "90908a", "f8f8f2", "272822", "5b5a4d", "4f4a2a", "f92672", "e6db74",
      "66d9ef", "f92672", "3e4a6b", "a6e22e", "66d9ef", "75715e", "272822"},
     {{{nullptr, 0}, {"f92672", 0}, {"e6db74", 0}, {"ae81ff", 0}, {"75715e", 0}, {"ae81ff", 0}, {"a6e22e", 0},
       {"66d9ef", 0}, {"a6e22e", 0}, {"ae81ff", 0}, {"ae81ff", 0}, {"66d9ef", 2}, {"f8f8f2", 0}, {"f92672", 0},
       {"fd971f", 2}, {nullptr, 0}, {"f8f8f2", 0}, {"fd971f", 2}}}},
    {"github-dark", "GitHub Dark", true,
     {"0d1117", "e6edf3", "161b22", "264f78", "6e7681", "e6edf3", "0d1117", "2d333b", "4d4a1f", "ff7b72", "d29922",
      "58a6ff", "f85149", "1f3a5f", "3fb950", "58a6ff", "f85149", "0d1117"},
     {{{nullptr, 0}, {"ff7b72", 0}, {"a5d6ff", 0}, {"79c0ff", 0}, {"8b949e", 0}, {"79c0ff", 0}, {"d2a8ff", 0},
       {"79c0ff", 0}, {"d2a8ff", 0}, {"79c0ff", 0}, {"79c0ff", 0}, {"ffa657", 0}, {"79c0ff", 0}, {"ff7b72", 0},
       {"ffa657", 0}, {nullptr, 0}, {nullptr, 0}, {"ffa657", 0}}}},
    {"github-light", "GitHub Light", false,
     {"ffffff", "1f2328", "f6f8fa", "cce2ff", "8c959f", "1f2328", "ffffff", "d8dee4", "fff8c5", "cf222e", "9a6700",
      "0969da", "cf222e", "ddf4ff", "4ac26b", "54aeff", "d1242f", "ffffff"},
     {{{nullptr, 0}, {"cf222e", 0}, {"0a3069", 0}, {"0550ae", 0}, {"6e7781", 0}, {"0550ae", 0}, {"8250df", 0},
       {"0550ae", 0}, {"8250df", 0}, {"0550ae", 0}, {"0550ae", 0}, {"953800", 0}, {"0550ae", 0}, {"cf222e", 0},
       {"953800", 0}, {nullptr, 0}, {nullptr, 0}, {"953800", 0}}}},
    {"solarized-light", "Solarized Light", false,
     {"fdf6e3", "586e75", "eee8d5", "e4ddc8", "93a1a1", "586e75", "fdf6e3", "d9d2c2", "f2e3a0", "dc322f", "b58900",
      "268bd2", "dc322f", "dbe7c9", "859900", "268bd2", "dc322f", "fdf6e3"},
     {{{nullptr, 0}, {"859900", 0}, {"2aa198", 0}, {"cb4b16", 0}, {"93a1a1", 2}, {"d33682", 0}, {"268bd2", 0},
       {"b58900", 0}, {"cb4b16", 0}, {"6c71c4", 0}, {"cb4b16", 0}, {"b58900", 0}, {"6c71c4", 0}, {"859900", 0},
       {"6c71c4", 0}, {nullptr, 0}, {"657b83", 0}}}},
};

ColorScheme fromLiteral(const SchemeLiteral& literal) {
    ColorScheme scheme;
    scheme.id = QLatin1StringView(literal.id);
    scheme.name = QLatin1StringView(literal.name);
    scheme.dark = literal.dark;
    for (std::size_t i = 0; i < kColorCount; ++i) {
        scheme.colors[i] = parseHexColor(QString::fromLatin1(literal.colors[i]));
    }
    for (std::size_t i = 0; i < kTokenCount; ++i) {
        const TokenLiteral& token = literal.tokens[i];
        scheme.tokens[i].foreground = token.foreground != nullptr ? parseHexColor(QString::fromLatin1(token.foreground)) : kNoColor;
        scheme.tokens[i].bold = (token.fontType & kFontBold) != 0;
        scheme.tokens[i].italic = (token.fontType & kFontItalic) != 0;
    }
    return scheme;
}

bool isDarkBackground(quint32 color) {
    if (color == kNoColor) {
        return true;
    }
    constexpr int kRedWeight = 299;
    constexpr int kGreenWeight = 587;
    constexpr int kBlueWeight = 114;
    constexpr int kWeightTotal = 1000;
    const int red = static_cast<int>((color >> 16) & 0xFF);
    const int green = static_cast<int>((color >> 8) & 0xFF);
    const int blue = static_cast<int>(color & 0xFF);
    return (red * kRedWeight + green * kGreenWeight + blue * kBlueWeight) / kWeightTotal < kDarkLuminance;
}

}  // namespace

const QStringList& schemeTokenNames() {
    static const QStringList names = {
        "none",     "keyword",          "string", "escape",   "comment",          "number",   "function",
        "function.builtin", "decorator", "constant", "constant.builtin", "type", "property", "operator",
        "variable.builtin", "variable", "punctuation", "parameter",
    };
    return names;
}

const QStringList& schemeColorNames() {
    static const QStringList names = {
        "editorBackground", "editorForeground", "currentLine",      "selection",     "lineNumber",
        "lineNumberCurrent", "gutterBackground", "matchingBracket", "searchHit",     "errorUnderline",
        "warningUnderline", "infoUnderline",     "breakpoint",      "executionLine", "vcsAdded",
        "vcsModified",      "vcsDeleted",        "consoleBackground",
    };
    return names;
}

quint32 parseHexColor(QStringView text) {
    QStringView digits = text.trimmed();
    if (digits.startsWith(u'#')) {
        digits = digits.mid(1);
    }
    // 八位數時多出的是透明度，丟掉 / With eight digits the extra pair is alpha, which is dropped.
    if (digits.size() > kHexDigits) {
        digits = digits.left(kHexDigits);
    }
    bool ok = false;
    const uint value = digits.toUInt(&ok, kHexBase);
    return ok && !digits.isEmpty() ? (value & kRgbMask) : kNoColor;
}

QString hexColorName(quint32 color) {
    if (color == kNoColor) {
        return {};
    }
    return QStringLiteral("#%1").arg(color & kRgbMask, kHexDigits, kHexBase, QLatin1Char('0'));
}

const QList<ColorScheme>& builtinColorSchemes() {
    static const QList<ColorScheme> schemes = [] {
        QList<ColorScheme> result;
        for (const SchemeLiteral& literal : kBuiltins) {
            result.append(fromLiteral(literal));
        }
        return result;
    }();
    return schemes;
}

const ColorScheme* findBuiltinScheme(const QString& idOrName) {
    for (const ColorScheme& scheme : builtinColorSchemes()) {
        if (scheme.id.compare(idOrName, Qt::CaseInsensitive) == 0 || scheme.name.compare(idOrName, Qt::CaseInsensitive) == 0) {
            return &scheme;
        }
    }
    return nullptr;
}

namespace {

// ---- .icls ----

struct IclsAttribute {
    QHash<QString, QString> fields;
    QString base;
    bool hasValue = false;
};

struct IclsFile {
    QString name;
    QString parent;
    QHash<QString, QString> colors;
    QHash<QString, IclsAttribute> attributes;
};

void readIclsColors(QXmlStreamReader& reader, IclsFile& file) {
    while (reader.readNextStartElement()) {
        if (reader.name() == QStringLiteral("option")) {
            file.colors.insert(reader.attributes().value("name").toString(), reader.attributes().value("value").toString());
        }
        reader.skipCurrentElement();
    }
}

IclsAttribute readIclsAttribute(QXmlStreamReader& reader) {
    IclsAttribute attribute;
    attribute.base = reader.attributes().value("baseAttributes").toString();
    while (reader.readNextStartElement()) {
        if (reader.name() == QStringLiteral("value")) {
            attribute.hasValue = true;
            while (reader.readNextStartElement()) {
                attribute.fields.insert(reader.attributes().value("name").toString(), reader.attributes().value("value").toString());
                reader.skipCurrentElement();
            }
        } else {
            reader.skipCurrentElement();
        }
    }
    return attribute;
}

void readIclsAttributes(QXmlStreamReader& reader, IclsFile& file) {
    while (reader.readNextStartElement()) {
        if (reader.name() == QStringLiteral("option")) {
            const QString name = reader.attributes().value("name").toString();
            file.attributes.insert(name, readIclsAttribute(reader));
        } else {
            reader.skipCurrentElement();
        }
    }
}

std::optional<IclsFile> readIcls(const QString& xml, QString* error) {
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement() || reader.name() != QStringLiteral("scheme")) {
        if (error != nullptr) {
            *error = QStringLiteral("not a colour scheme (.icls) file");
        }
        return std::nullopt;
    }
    IclsFile file;
    file.name = reader.attributes().value("name").toString();
    file.parent = reader.attributes().value("parent_scheme").toString();
    while (reader.readNextStartElement()) {
        if (reader.name() == QStringLiteral("colors")) {
            readIclsColors(reader, file);
        } else if (reader.name() == QStringLiteral("attributes")) {
            readIclsAttributes(reader, file);
        } else {
            reader.skipCurrentElement();
        }
    }
    if (reader.hasError()) {
        if (error != nullptr) {
            *error = reader.errorString();
        }
        return std::nullopt;
    }
    return file;
}

// 屬性的某個欄位，沿著 baseAttributes 往上找；只看這個檔案自己寫的
// A field of an attribute, following baseAttributes; only what this file itself defines counts.
std::optional<QString> attributeField(const IclsFile& file, const QString& name, const QString& field) {
    constexpr int kMaxDepth = 8;
    QString current = name;
    for (int depth = 0; depth < kMaxDepth && file.attributes.contains(current); ++depth) {
        const IclsAttribute& attribute = file.attributes[current];
        if (attribute.hasValue) {
            return attribute.fields.value(field);
        }
        current = attribute.base;
    }
    return std::nullopt;
}

struct ColorSource {
    SchemeColor color;
    const char* attribute;  // 空表示在 <colors> 裡 / Null when the value is in <colors>.
    const char* key;
};

const ColorSource kColorSources[] = {
    {SchemeColor::EditorBackground, "TEXT", "BACKGROUND"},
    {SchemeColor::EditorForeground, "TEXT", "FOREGROUND"},
    {SchemeColor::CurrentLine, nullptr, "CARET_ROW_COLOR"},
    {SchemeColor::Selection, nullptr, "SELECTION_BACKGROUND"},
    {SchemeColor::LineNumber, nullptr, "LINE_NUMBERS_COLOR"},
    {SchemeColor::LineNumberCurrent, nullptr, "LINE_NUMBER_ON_CARET_ROW_COLOR"},
    {SchemeColor::GutterBackground, nullptr, "GUTTER_BACKGROUND"},
    {SchemeColor::MatchingBracket, "MATCHED_BRACE_ATTRIBUTES", "BACKGROUND"},
    {SchemeColor::SearchHit, "SEARCH_RESULT_ATTRIBUTES", "BACKGROUND"},
    {SchemeColor::ErrorUnderline, "ERRORS_ATTRIBUTES", "EFFECT_COLOR"},
    {SchemeColor::WarningUnderline, "WARNING_ATTRIBUTES", "EFFECT_COLOR"},
    {SchemeColor::InfoUnderline, "WEAK_WARNING_ATTRIBUTES", "EFFECT_COLOR"},
    {SchemeColor::ExecutionLine, "EXECUTIONPOINT_ATTRIBUTES", "BACKGROUND"},
    {SchemeColor::VcsAdded, nullptr, "ADDED_LINES_COLOR"},
    {SchemeColor::VcsModified, nullptr, "MODIFIED_LINES_COLOR"},
    {SchemeColor::VcsDeleted, nullptr, "DELETED_LINES_COLOR"},
    {SchemeColor::ConsoleBackground, nullptr, "CONSOLE_BACKGROUND_KEY"},
};

// 每個語法類別依序要找的 IntelliJ 屬性 / The IntelliJ attributes tried, in order, for each category.
const std::array<QStringList, kTokenCount>& tokenSources() {
    static const std::array<QStringList, kTokenCount> sources = {
        QStringList{},
        {"PY.KEYWORD", "DEFAULT_KEYWORD"},
        {"PY.STRING", "DEFAULT_STRING"},
        {"PY.VALID_STRING_ESCAPE", "DEFAULT_VALID_STRING_ESCAPE"},
        {"PY.LINE_COMMENT", "DEFAULT_LINE_COMMENT"},
        {"PY.NUMBER", "DEFAULT_NUMBER"},
        {"PY.FUNC_DEFINITION", "DEFAULT_FUNCTION_DECLARATION"},
        {"PY.BUILTIN_NAME", "DEFAULT_PREDEFINED_SYMBOL"},
        {"PY.DECORATOR", "DEFAULT_METADATA"},
        {"DEFAULT_CONSTANT"},
        {"PY.KEYWORD", "DEFAULT_KEYWORD"},
        {"PY.CLASS_DEFINITION", "DEFAULT_CLASS_NAME"},
        {"DEFAULT_INSTANCE_FIELD"},
        {"PY.OPERATION_SIGN", "DEFAULT_OPERATION_SIGN"},
        {"PY.SELF_PARAMETER", "DEFAULT_PARAMETER"},
        {"DEFAULT_IDENTIFIER"},
        {"PY.COMMA", "DEFAULT_COMMA"},
        {"PY.PARAMETER", "DEFAULT_PARAMETER"},
    };
    return sources;
}

void applyIclsColors(const IclsFile& file, ColorScheme& scheme) {
    for (const ColorSource& source : kColorSources) {
        std::optional<QString> value;
        if (source.attribute == nullptr) {
            const QString key = QLatin1StringView(source.key);
            if (file.colors.contains(key)) {
                value = file.colors.value(key);
            }
        } else {
            value = attributeField(file, QLatin1StringView(source.attribute), QLatin1StringView(source.key));
        }
        if (value.has_value() && parseHexColor(*value) != kNoColor) {
            scheme.setColor(source.color, parseHexColor(*value));
        }
    }
}

void applyIclsTokens(const IclsFile& file, ColorScheme& scheme) {
    for (std::size_t i = 0; i < kTokenCount; ++i) {
        for (const QString& name : tokenSources()[i]) {
            const std::optional<QString> foreground = attributeField(file, name, QStringLiteral("FOREGROUND"));
            if (!foreground.has_value()) {
                continue;
            }
            const int fontType = attributeField(file, name, QStringLiteral("FONT_TYPE")).value_or(QString()).toInt();
            SchemeToken& token = scheme.tokens[i];
            token.foreground = parseHexColor(*foreground);
            token.background = parseHexColor(attributeField(file, name, QStringLiteral("BACKGROUND")).value_or(QString()));
            token.bold = (fontType & kFontBold) != 0;
            token.italic = (fontType & kFontItalic) != 0;
            break;
        }
    }
}

// 找不到對應的內建配色時，依名稱猜深淺 / Without a matching built-in, guess dark or light from the name.
const ColorScheme& parentScheme(const QString& parent) {
    if (const ColorScheme* found = findBuiltinScheme(parent)) {
        return *found;
    }
    const bool light = parent.contains(QStringLiteral("Light"), Qt::CaseInsensitive)
                       || parent.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0;
    return *findBuiltinScheme(light ? QStringLiteral("intellij-light") : QStringLiteral("darcula"));
}

}  // namespace

std::optional<ColorScheme> parseIclsScheme(const QString& xml, QString* error) {
    const std::optional<IclsFile> file = readIcls(xml, error);
    if (!file.has_value()) {
        return std::nullopt;
    }
    ColorScheme scheme = parentScheme(file->parent);
    scheme.name = file->name.isEmpty() ? scheme.name : file->name;
    scheme.id = scheme.name.toLower().replace(u' ', u'-');
    applyIclsColors(*file, scheme);
    applyIclsTokens(*file, scheme);
    scheme.dark = isDarkBackground(scheme.color(SchemeColor::EditorBackground));
    return scheme;
}

namespace {

void applyJsonToken(const QJsonValue& value, SchemeToken& token) {
    if (value.isString()) {
        token = SchemeToken{};
        token.foreground = parseHexColor(value.toString());
        return;
    }
    const QJsonObject object = value.toObject();
    token.foreground = parseHexColor(object.value("foreground").toString());
    token.background = parseHexColor(object.value("background").toString());
    token.bold = object.value("bold").toBool();
    token.italic = object.value("italic").toBool();
}

}  // namespace

std::optional<ColorScheme> parseJsonScheme(const QByteArray& json, QString* error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (!document.isObject()) {
        if (error != nullptr) {
            *error = parseError.error != QJsonParseError::NoError ? parseError.errorString() : QStringLiteral("not a JSON object");
        }
        return std::nullopt;
    }
    const QJsonObject root = document.object();
    ColorScheme scheme = parentScheme(root.value("parent").toString(QStringLiteral("islands-dark")));
    scheme.name = root.value("name").toString(scheme.name);
    scheme.id = scheme.name.toLower().replace(u' ', u'-');
    const QJsonObject colors = root.value("colors").toObject();
    for (auto it = colors.begin(); it != colors.end(); ++it) {
        const qsizetype index = schemeColorNames().indexOf(it.key());
        if (index >= 0) {
            scheme.colors[static_cast<std::size_t>(index)] = parseHexColor(it.value().toString());
        }
    }
    const QJsonObject tokens = root.value("tokens").toObject();
    for (auto it = tokens.begin(); it != tokens.end(); ++it) {
        const qsizetype index = schemeTokenNames().indexOf(it.key());
        if (index >= 0) {
            applyJsonToken(it.value(), scheme.tokens[static_cast<std::size_t>(index)]);
        }
    }
    scheme.dark = root.contains("dark") ? root.value("dark").toBool() : isDarkBackground(scheme.color(SchemeColor::EditorBackground));
    return scheme;
}

std::optional<ColorScheme> loadColorSchemeFile(const QString& path, QString* error) {
    const auto bytes = readPluginFile(path, kMaxSchemeFileBytes, error);
    return bytes.isEmpty() ? std::nullopt : parseSchemeFile(path, bytes, error);
}

std::optional<ColorScheme> parseSchemeFile(const QString& path, const QByteArray& bytes, QString* error) {
    const bool json = QFileInfo(path).suffix().compare(QStringLiteral("json"), Qt::CaseInsensitive) == 0;
    std::optional<ColorScheme> scheme = json ? parseJsonScheme(bytes, error) : parseIclsScheme(QString::fromUtf8(bytes), error);
    if (scheme.has_value()) {
        // 檔案來的配色以檔名當 id，和內建的不會撞名 / A file's scheme takes its id from the file name, apart from built-ins.
        scheme->id = QStringLiteral("file:") + QFileInfo(path).completeBaseName().toLower();
        scheme->source = QFileInfo(path).absoluteFilePath();
    }
    return scheme;
}

}  // namespace je
