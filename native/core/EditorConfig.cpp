#include "core/EditorConfig.h"

#include "core/TextEncodings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

namespace je {

namespace {

constexpr char kFileName[] = ".editorconfig";
constexpr int kMaxFolders = 64;
constexpr int kMaxGlobCharacters = 4096;
constexpr int kMaxBraceGroups = 64;
constexpr qint64 kMaxConfigBytes = 256 * 1024;
constexpr qint64 kMaxTotalBytes = 1024 * 1024;

// 萬用字元轉成的正規表示式，加上 {m..n} 數字範圍要在比對後檢查的群組
// A glob turned into a regular expression, plus the {m..n} number ranges checked after matching.
struct GlobRegex {
    QString pattern;
    QList<std::pair<int, int>> ranges;
};

qsizetype matchingBrace(const QString& glob, qsizetype open) {
    int depth = 0;
    for (qsizetype i = open; i < glob.size(); ++i) {
        if (glob[i] == u'\\') {
            ++i;
        } else if (glob[i] == u'{') {
            ++depth;
        } else if (glob[i] == u'}' && --depth == 0) {
            return i;
        }
    }
    return -1;
}

// 頂層（不在巢狀大括號裡）的逗號切開 / Split at commas that are not inside nested braces.
QStringList splitAlternatives(const QString& body) {
    QStringList parts;
    QString current;
    int depth = 0;
    for (qsizetype i = 0; i < body.size(); ++i) {
        const QChar ch = body[i];
        if (ch == u'\\' && i + 1 < body.size()) {
            current += ch;
            current += body[++i];
            continue;
        }
        depth += ch == u'{' ? 1 : (ch == u'}' ? -1 : 0);
        if (ch == u',' && depth == 0) {
            parts.append(current);
            current.clear();
        } else {
            current += ch;
        }
    }
    parts.append(current);
    return parts;
}

void appendGlob(const QString& glob, GlobRegex& out);

void appendBrace(const QString& body, GlobRegex& out) {
    static const QRegularExpression range(QStringLiteral(R"(^([+-]?\d+)\.\.([+-]?\d+)$)"));
    if (const QRegularExpressionMatch match = range.match(body); match.hasMatch()) {
        // 只有數字範圍會建立捕捉群組，所以範圍清單的順序就是群組編號的順序
        // Only number ranges create capture groups, so the range list lines up with the group numbers.
        out.pattern += QStringLiteral("([+-]?\\d+)");
        const int low = match.captured(1).toInt();
        const int high = match.captured(2).toInt();
        out.ranges.append({std::min(low, high), std::max(low, high)});
        return;
    }
    const QStringList parts = splitAlternatives(body);
    if (parts.size() < 2) {
        // 只有一項的 {x} 照字面比對 / A single {x} is matched literally.
        out.pattern += QRegularExpression::escape(u'{' + body + u'}');
        return;
    }
    out.pattern += QStringLiteral("(?:");
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            out.pattern += u'|';
        }
        appendGlob(parts[i], out);
    }
    out.pattern += u')';
}

qsizetype appendClass(const QString& glob, qsizetype open, GlobRegex& out) {
    const qsizetype close = glob.indexOf(u']', open + 1);
    const QString body = close < 0 ? QString() : glob.mid(open + 1, close - open - 1);
    // 沒有右括號，或類別裡有 /（不能跨資料夾）時照字面比對 / No closing bracket, or a / inside: literal.
    if (close < 0 || body.contains(u'/')) {
        out.pattern += QStringLiteral("\\[");
        return open;
    }
    const bool negated = body.startsWith(u'!') || body.startsWith(u'^');
    QString inner = negated ? body.mid(1) : body;
    inner.replace(u'\\', QStringLiteral("\\\\")).replace(u'[', QStringLiteral("\\["));
    out.pattern += negated ? QStringLiteral("[^/") + inner + u']' : u'[' + inner + u']';
    return close;
}

void appendGlob(const QString& glob, GlobRegex& out) {
    for (qsizetype i = 0; i < glob.size(); ++i) {
        const QChar ch = glob[i];
        if (ch == u'\\' && i + 1 < glob.size()) {
            out.pattern += QRegularExpression::escape(QString(glob[++i]));
        } else if (ch == u'*' && i + 1 < glob.size() && glob[i + 1] == u'*') {
            out.pattern += QStringLiteral(".*");
            ++i;
        } else if (ch == u'*') {
            out.pattern += QStringLiteral("[^/]*");
        } else if (ch == u'?') {
            out.pattern += QStringLiteral("[^/]");
        } else if (ch == u'[') {
            i = appendClass(glob, i, out);
        } else if (ch == u'{' && matchingBrace(glob, i) > i) {
            const qsizetype close = matchingBrace(glob, i);
            appendBrace(glob.mid(i + 1, close - i - 1), out);
            i = close;
        } else {
            out.pattern += QRegularExpression::escape(QString(ch));
        }
    }
}

bool parseBool(const QString& value, std::optional<bool>* target) {
    if (value == QStringLiteral("true") || value == QStringLiteral("false")) {
        *target = value == QStringLiteral("true");
        return true;
    }
    return false;
}

QString encodingFor(const QString& charset) {
    static const QHash<QString, QString> names = {
        {QStringLiteral("utf-8"), QStringLiteral("UTF-8")},
        {QStringLiteral("utf-8-bom"), QLatin1StringView(kUtf8BomName)},
        {QStringLiteral("latin1"), QStringLiteral("ISO-8859-1")},
        {QStringLiteral("utf-16le"), QStringLiteral("UTF-16LE")},
        {QStringLiteral("utf-16be"), QStringLiteral("UTF-16BE")},
    };
    return names.value(charset);
}

}  // namespace

EditorConfigFile parseEditorConfig(const QString& text) {
    EditorConfigFile file;
    static const QRegularExpression section(QStringLiteral(R"(^\[(.*)\]$)"));
    for (QString line : text.split(u'\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(u'#') || line.startsWith(u';')) {
            continue;
        }
        if (const QRegularExpressionMatch match = section.match(line); match.hasMatch()) {
            file.sections.append({match.captured(1), {}});
            continue;
        }
        const qsizetype separator = line.indexOf(u'=');
        if (separator <= 0) {
            continue;
        }
        const QString name = line.left(separator).trimmed().toLower();
        const QString value = line.mid(separator + 1).trimmed();
        if (file.sections.isEmpty()) {
            // 第一節之前只有 root 有意義 / Before the first section only root means anything.
            file.root = file.root || (name == QStringLiteral("root") && value.toLower() == QStringLiteral("true"));
            continue;
        }
        file.sections.last().properties.append({name, value});
    }
    return file;
}

bool editorConfigGlobMatches(const QString& glob, const QString& relativePath) {
    if (glob.size() > kMaxGlobCharacters || glob.count(u'{') > kMaxBraceGroups) {
        return false;
    }
    QString pattern = glob;
    GlobRegex regex;
    if (pattern.contains(u'/')) {
        // 有 / 的樣式相對於 .editorconfig 所在的資料夾 / A pattern with / is relative to the .editorconfig's folder.
        if (pattern.startsWith(u'/')) {
            pattern.remove(0, 1);
        }
    } else {
        regex.pattern = QStringLiteral("(?:.*/)?");
    }
    appendGlob(pattern, regex);
    const QRegularExpression expression(QStringLiteral("(*LIMIT_MATCH=50000)(*LIMIT_DEPTH=256)^") + regex.pattern + u'$');
    if (!expression.isValid()) {
        return false;
    }
    const QRegularExpressionMatch match = expression.match(relativePath);
    if (!match.hasMatch()) {
        return false;
    }
    // 數字範圍依出現順序對應到捕捉群組 / Number ranges map onto the capture groups in order.
    for (qsizetype i = 0; i < regex.ranges.size(); ++i) {
        const int value = match.captured(static_cast<int>(i) + 1).toInt();
        if (value < regex.ranges[i].first || value > regex.ranges[i].second) {
            return false;
        }
    }
    return true;
}

QHash<QString, QString> resolveEditorConfig(const QString& filePath, const ConfigReader& read,
                                             const std::atomic_bool* cancel) {
    // 由近到遠收集，遇到 root = true 就停；套用時由遠到近，近的覆蓋遠的
    // Collect from near to far, stopping at root = true; apply from far to near so nearer files win.
    QList<std::pair<QString, EditorConfigFile>> files;
    // 只拿路徑字串往上走，不靠資料夾存在與否 / Walk up the path text alone, whatever exists on disk.
    QString directory = QFileInfo(filePath).absolutePath();
    while (!cancel || !cancel->load()) {
        if (const std::optional<QString> text = read(QDir(directory).filePath(QLatin1StringView(kFileName)))) {
            files.prepend({directory, parseEditorConfig(*text)});
            if (files.first().second.root) {
                break;
            }
        }
        const QString parent = QFileInfo(directory).path();
        if (parent == directory || parent.isEmpty()) {
            break;
        }
        directory = parent;
    }
    QHash<QString, QString> properties;
    const QString absolute = QFileInfo(filePath).absoluteFilePath();
    for (const auto& [folder, file] : std::as_const(files)) {
        const QString relative = QDir(folder).relativeFilePath(absolute);
        for (const EditorConfigSection& section : file.sections) {
            if (cancel && cancel->load()) {
                return {};
            }
            if (editorConfigGlobMatches(section.glob, relative)) {
                for (const auto& [name, value] : section.properties) {
                    properties.insert(name, value.toLower());
                }
            }
        }
    }
    return properties;
}

bool EditorConfigRules::isEmpty() const {
    return !useTabs && indentSize == 0 && tabWidth == 0 && lineSeparator.isEmpty() && encoding.isEmpty()
           && !trimTrailingWhitespace && !insertFinalNewline && maxLineLength == 0;
}

EditorConfigRules editorConfigRules(const QHash<QString, QString>& properties) {
    EditorConfigRules rules;
    const QString style = properties.value(QStringLiteral("indent_style"));
    if (style == QStringLiteral("tab") || style == QStringLiteral("space")) {
        rules.useTabs = style == QStringLiteral("tab");
    }
    rules.tabWidth = properties.value(QStringLiteral("tab_width")).toInt();
    const QString size = properties.value(QStringLiteral("indent_size"));
    rules.indentSize = size == QStringLiteral("tab") ? rules.tabWidth : size.toInt();
    // 規格：indent_size 沒給而用 tab 時等於 tab_width；tab_width 沒給時等於 indent_size
    // The spec: with tabs and no indent_size it equals tab_width; without tab_width it equals indent_size.
    if (rules.indentSize == 0 && rules.useTabs.value_or(false)) {
        rules.indentSize = rules.tabWidth;
    }
    if (rules.tabWidth == 0) {
        rules.tabWidth = rules.indentSize;
    }
    static const QHash<QString, QString> separators = {
        {QStringLiteral("lf"), QStringLiteral("\n")}, {QStringLiteral("crlf"), QStringLiteral("\r\n")}, {QStringLiteral("cr"), QStringLiteral("\r")}};
    rules.lineSeparator = separators.value(properties.value(QStringLiteral("end_of_line")));
    rules.encoding = encodingFor(properties.value(QStringLiteral("charset")));
    parseBool(properties.value(QStringLiteral("trim_trailing_whitespace")), &rules.trimTrailingWhitespace);
    parseBool(properties.value(QStringLiteral("insert_final_newline")), &rules.insertFinalNewline);
    const QString maximum = properties.value(QStringLiteral("max_line_length"));
    rules.maxLineLength = maximum == QStringLiteral("off") ? 0 : maximum.toInt();
    return rules;
}

EditorConfigRules readEditorConfig(const QString& filePath, const std::atomic_bool* cancel) {
    if (filePath.isEmpty()) {
        return {};
    }
    int folders = kMaxFolders;
    qint64 remaining = kMaxTotalBytes;
    const auto read = [cancel, &folders, &remaining](const QString& path) -> std::optional<QString> {
        if ((cancel && cancel->load()) || --folders < 0 || remaining <= 0) {
            return {};
        }
        QFile file(path);
        const QFileInfo info(path);
        const auto limit = std::min(remaining, kMaxConfigBytes);
        if (!info.isFile() || info.size() > limit || !file.open(QIODevice::ReadOnly)) {
            return {};
        }
        const auto bytes = file.read(limit + 1);
        if (bytes.size() > limit || file.error() != QFile::NoError) {
            return {};
        }
        remaining -= bytes.size();
        return QString::fromUtf8(bytes);
    };
    const auto properties = resolveEditorConfig(filePath, read, cancel);
    return (cancel && cancel->load()) ? EditorConfigRules{} : editorConfigRules(properties);
}

}  // namespace je
