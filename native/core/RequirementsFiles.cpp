// 需求檔的讀寫：pip 需求檔、pyproject.toml、-r 引入、已安裝套件的查詢、Sync Python Requirements 與 import 掃描。
// Reading and writing requirements: pip files, pyproject.toml, -r includes, the installed-package query, Sync Python
// Requirements and the import scan.

#include "core/Requirements.h"

#include "core/PythonPackages.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr qint64 kMaxIncludeBytes = qint64{1024} * 1024;
constexpr char kOutputMarker[] = "JEDITOR-PACKAGES";
constexpr int kTripleQuote = 3;

// 先清掉 sys.path 裡的目前資料夾，專案裡同名的模組（json.py）才不會被載入；不經 pip，uv 的環境也能用。
// The current folder leaves sys.path first, so a project module of the same name (json.py) is never imported; pip
// is not needed, so uv's environments work too.
constexpr char kInstalledScript[] = R"py(import sys
sys.path[:] = [p for p in sys.path if p not in ('', '.')]
import json, os, platform
from importlib import metadata
versions = {}
for dist in metadata.distributions():
    try:
        name = dist.metadata['Name']
    except Exception:
        name = None
    if name and name not in versions:
        versions[name] = dist.version
systems = {'win32': 'Windows', 'darwin': 'Darwin'}
system = systems.get(sys.platform) or ('Linux' if sys.platform.startswith('linux') else platform.system())
environment = {
    'python_version': '%d.%d' % sys.version_info[:2],
    'python_full_version': platform.python_version(),
    'sys_platform': sys.platform,
    'platform_system': system,
    'os_name': os.name,
    'implementation_name': sys.implementation.name,
    'platform_python_implementation': platform.python_implementation(),
}
result = {'versions': versions, 'environment': environment}
if 'modules' in sys.argv[1:]:
    find = getattr(metadata, 'packages_distributions', None)
    result['modules'] = find() if find else {}
sys.stdout.write('\nJEDITOR-PACKAGES\n' + json.dumps(result))
)py";

/// 以 \ 接起來的一行，以及它佔的實體行 / One line joined across trailing backslashes, and the physical lines it spans.
struct LogicalLine {
    QString text;
    int first = 0;
    int last = 0;
};

QStringList physicalLines(const QString& text) {
    QStringList lines = text.split(u'\n');
    for (QString& line : lines) {
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
    }
    return lines;
}

QString withoutComment(const QString& line) {
    // pip：# 在行首或空白之後才是註解，網址裡的 #egg= 不是 / pip: # starts a comment only at the start or after
    // whitespace, so a URL's #egg= is not one.
    static thread_local const QRegularExpression comment(QStringLiteral(R"re((^|\s)#.*$)re"));
    return QString(line).remove(comment);
}

QList<LogicalLine> logicalLines(const QStringList& lines) {
    QList<LogicalLine> result;
    LogicalLine current;
    bool open = false;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        QString line = lines.at(i);
        if (!open) {
            current = {QString(), i, i};
        }
        current.last = i;
        // 註解行會結束續行 / A comment line ends a continuation.
        open = line.endsWith(u'\\') && !line.trimmed().startsWith(u'#');
        if (open) {
            line.chop(1);
        }
        current.text += line;
        if (!open) {
            result.append(current);
        }
    }
    if (open) {
        result.append(current);
    }
    return result;
}

bool isArchiveOrPath(const QString& text) {
    static thread_local const QRegularExpression pattern(
        QStringLiteral(R"re((^[./\\~]|^[A-Za-z]:[\\/]|\.(whl|zip|tar\.gz|tgz|tar\.bz2|tar\.xz)$))re"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern.match(text).hasMatch();
}

/// -r／--requirement 的路徑；不是這種選項時為空 / The path of -r or --requirement; empty for anything else.
QString includePath(const QString& text) {
    static thread_local const QRegularExpression pattern(QStringLiteral(R"re(^(?:-r|--requirement)(?:\s*=\s*|\s*)(\S.*)$)re"));
    const QRegularExpressionMatch match = pattern.match(text);
    return match.hasMatch() ? match.captured(1).trimmed() : QString();
}

/// 一行邏輯行的內容：需求、-r 路徑或都不是 / What a logical line holds: a requirement, a -r path or neither.
struct LineContent {
    std::optional<Requirement> requirement;
    QString include;
};

LineContent classifyLine(const QString& logical) {
    // 每筆需求自己的選項（--hash=…）不屬於 PEP 508 / Per-requirement options (--hash=…) are not part of PEP 508.
    static thread_local const QRegularExpression options(QStringLiteral(R"re(\s--\S.*$)re"));
    const QString text = withoutComment(logical).trimmed();
    if (text.startsWith(u'-')) {
        return {std::nullopt, includePath(text)};
    }
    const QString requirementText = QString(text).remove(options).trimmed();
    if (requirementText.isEmpty() || isArchiveOrPath(requirementText)) {
        return {};
    }
    return {parseRequirement(requirementText), {}};
}

void locate(Requirement& requirement, const QString& firstLine, int line) {
    // 註解只從行尾拿掉，欄位不變 / A comment is cut from the end only, so columns stay put.
    const QString visible = withoutComment(firstLine);
    const qsizetype column = std::max<qsizetype>(0, visible.indexOf(requirement.name));
    qsizetype end = visible.size();
    while (end > column && visible.at(end - 1).isSpace()) {
        --end;
    }
    requirement.line = line;
    requirement.column = static_cast<int>(column);
    requirement.length = static_cast<int>(std::max<qsizetype>(1, end - column));
}

/// pyproject.toml 的最小掃描器：只認得表頭、鍵值、陣列與字串，找出 [project] 的相依套件。
/// A minimal pyproject.toml scanner: it knows headers, key/value pairs, arrays and strings, enough to find
/// [project]'s dependencies.
class PyprojectScanner {
public:
    explicit PyprojectScanner(const QString& text) : text_(text) {}

    QList<Requirement> scan() {
        while (pos_ < text_.size()) {
            skipSpaces();
            const QChar c = peek();
            if (c == u'\n') {
                advance();
            } else if (c == u'#') {
                skipToLineEnd();
            } else if (c == u'[') {
                readHeader();
            } else {
                readKeyValue();
            }
        }
        return found_;
    }

private:
    QChar peek(qsizetype offset = 0) const { return pos_ + offset < text_.size() ? text_.at(pos_ + offset) : QChar(); }

    void advance() {
        if (peek() == u'\n') {
            ++line_;
            lineStart_ = pos_ + 1;
        }
        ++pos_;
    }

    void skipSpaces() {
        while (peek() == u' ' || peek() == u'\t' || peek() == u'\r') {
            advance();
        }
    }

    void skipToLineEnd() {
        while (pos_ < text_.size() && peek() != u'\n') {
            advance();
        }
    }

    bool atTripleQuote() const {
        const QChar quote = peek();
        return (quote == u'"' || quote == u'\'') && peek(1) == quote && peek(2) == quote;
    }

    void readHeader() {
        advance();
        if (peek() == u'[') {
            advance();
        }
        QString name;
        while (pos_ < text_.size() && peek() != u']' && peek() != u'\n') {
            name += peek();
            advance();
        }
        table_ = name.remove(u' ').remove(u'"').remove(u'\'');
        skipToLineEnd();
    }

    void readKeyValue() {
        QString key;
        while (pos_ < text_.size() && peek() != u'=' && peek() != u'\n') {
            key += peek();
            advance();
        }
        if (peek() != u'=') {
            return;
        }
        advance();
        skipSpaces();
        key = key.trimmed().remove(u'"').remove(u'\'').remove(u' ');
        const bool project = table_ == QLatin1String("project");
        const bool collect = (project && key == QLatin1String("dependencies"))
                             || (project && key.startsWith(QLatin1String("optional-dependencies.")))
                             || table_ == QLatin1String("project.optional-dependencies");
        readValue(collect);
        skipToLineEnd();
    }

    void readValue(bool collect) {
        const QChar c = peek();
        if (c == u'[') {
            advance();
            readArray(collect);
        } else if (atTripleQuote()) {
            skipMultilineString();
        } else if (c == u'"' || c == u'\'') {
            advance();
            readString(c);
        } else if (c == u'{') {
            skipInlineTable();
        }
    }

    void readArray(bool collect) {
        while (pos_ < text_.size()) {
            const QChar c = peek();
            if (c == u']') {
                advance();
                return;
            }
            if (c == u'#') {
                skipToLineEnd();
            } else if (atTripleQuote()) {
                skipMultilineString();
            } else if (c == u'"' || c == u'\'') {
                advance();
                const int line = line_;
                const auto column = static_cast<int>(pos_ - lineStart_);
                const QString value = readString(c);
                addRequirement(collect, value, line, column);
            } else if (c == u'[') {
                advance();
                readArray(false);
            } else if (c == u'{') {
                skipInlineTable();
            } else {
                advance();
            }
        }
    }

    void addRequirement(bool collect, const QString& value, int line, int column) {
        if (!collect) {
            return;
        }
        if (auto requirement = parseRequirement(value)) {
            requirement->line = line;
            requirement->column = column;
            requirement->length = static_cast<int>(std::max<qsizetype>(1, value.size()));
            found_.append(*requirement);
        }
    }

    QString readString(QChar quote) {
        QString value;
        while (pos_ < text_.size() && peek() != quote && peek() != u'\n') {
            // 基本字串的跳脫只取下一個字元，需求字串裡幾乎用不到 / A basic string escape keeps the next character;
            // requirement strings hardly ever need one.
            if (quote == u'"' && peek() == u'\\') {
                advance();
            }
            value += peek();
            advance();
        }
        if (peek() == quote) {
            advance();
        }
        return value;
    }

    void skipMultilineString() {
        const QChar quote = peek();
        for (int i = 0; i < kTripleQuote; ++i) {
            advance();
        }
        while (pos_ < text_.size() && !atTripleQuoteOf(quote)) {
            if (quote == u'"' && peek() == u'\\') {
                advance();
            }
            advance();
        }
        for (int i = 0; i < kTripleQuote && pos_ < text_.size(); ++i) {
            advance();
        }
    }

    bool atTripleQuoteOf(QChar quote) const { return peek() == quote && peek(1) == quote && peek(2) == quote; }

    void skipInlineTable() {
        int depth = 0;
        while (pos_ < text_.size()) {
            const QChar c = peek();
            if (c == u'"' || c == u'\'') {
                advance();
                readString(c);
                continue;
            }
            advance();
            if (c == u'{') {
                ++depth;
            } else if (c == u'}' && --depth == 0) {
                return;
            }
        }
    }

    const QString& text_;
    qsizetype pos_ = 0;
    qsizetype lineStart_ = 0;
    int line_ = 0;
    QString table_;
    QList<Requirement> found_;
};

bool isInside(const QString& path, const QString& root) {
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity kCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity kCase = Qt::CaseSensitive;
#endif
    return path.compare(root, kCase) == 0 || path.startsWith(root.endsWith(u'/') ? root : root + u'/', kCase);
}

QString rewrittenLine(const Requirement& requirement, const QString& version, VersionPolicy policy, const QString& firstLine) {
    QString name = requirement.name;
    if (!requirement.extras.isEmpty()) {
        name += u'[' + requirement.extras.join(u',') + u']';
    }
    QString line = requirementLine(name, version, policy);
    if (!requirement.marker.isEmpty()) {
        line += QStringLiteral("; ") + requirement.marker;
    }
    // 留下原本行尾的註解 / Keep the comment that ended the original line.
    static thread_local const QRegularExpression comment(QStringLiteral(R"re(\s#.*$)re"));
    const QRegularExpressionMatch match = comment.match(firstLine);
    return match.hasMatch() ? line + u' ' + match.captured(0).trimmed() : line;
}

QString openedTripleQuote(const QString& line) {
    if (line.count(QLatin1String("\"\"\"")) % 2 == 1) {
        return QStringLiteral("\"\"\"");
    }
    return line.count(QLatin1String("'''")) % 2 == 1 ? QStringLiteral("'''") : QString();
}

void addImportedNames(const QString& names, QSet<QString>& modules) {
    static thread_local const QRegularExpression identifier(QStringLiteral(R"re(^[A-Za-z_][A-Za-z0-9_]*$)re"));
    const QString code = withoutComment(names);
    for (const QString& part : code.split(u',', Qt::SkipEmptyParts)) {
        const QString word = part.trimmed().section(u' ', 0, 0).remove(u'(').remove(u')');
        const QString module = word.section(u'.', 0, 0);
        if (identifier.match(module).hasMatch()) {
            modules.insert(module);
        }
    }
}

}  // namespace

ParsedRequirements parseRequirementsText(const QString& text) {
    ParsedRequirements parsed;
    const QStringList lines = physicalLines(text);
    for (const LogicalLine& logical : logicalLines(lines)) {
        LineContent content = classifyLine(logical.text);
        if (!content.include.isEmpty()) {
            parsed.includes.append(content.include);
        } else if (content.requirement) {
            locate(*content.requirement, lines.at(logical.first), logical.first);
            parsed.requirements.append(*content.requirement);
        }
    }
    return parsed;
}

QList<Requirement> parsePyprojectDependencies(const QString& text) {
    return PyprojectScanner(text).scan();
}

QList<Requirement> readIncludedRequirements(const QString& filePath, const QStringList& includes, const QString& root) {
    const QFileInfo self(filePath);
    const QDir base = self.absoluteDir();
    const QString rootPath = QFileInfo(root.isEmpty() ? base.absolutePath() : root).canonicalFilePath();
    QList<Requirement> requirements;
    for (const QString& include : includes) {
        const QString path = QFileInfo(QDir::cleanPath(base.absoluteFilePath(include))).canonicalFilePath();
        // 只讀專案裡的檔案；網址與自己不讀 / Only files inside the project; never a URL or the file itself.
        if (include.contains(QLatin1String("://")) || path.isEmpty() || rootPath.isEmpty() || !isInside(path, rootPath)
            || path == self.canonicalFilePath()) {
            continue;
        }
        QFile file(path);
        if (file.size() > kMaxIncludeBytes || !file.open(QIODevice::ReadOnly)) {
            continue;
        }
        QList<Requirement> found = parseRequirementsText(QString::fromUtf8(file.read(kMaxIncludeBytes))).requirements;
        for (Requirement& requirement : found) {
            requirement.line = -1;
        }
        requirements += found;
    }
    return requirements;
}

QStringList installedPackagesCommand(const QString& python, bool withModules) {
    // -E：不理會 PYTHONPATH 之類的環境變數；使用者 site-packages 保留，和 pip list 看到的一樣
    // -E ignores PYTHONPATH and similar variables; the user site-packages stays, as pip list sees it.
    QStringList command{python, QStringLiteral("-E"), QStringLiteral("-X"), QStringLiteral("utf8"), QStringLiteral("-c"),
                        QString::fromLatin1(kInstalledScript)};
    if (withModules) {
        command.append(QStringLiteral("modules"));
    }
    return command;
}

std::optional<InstalledPackages> parseInstalledPackages(const QByteArray& output) {
    const qsizetype marker = output.lastIndexOf(kOutputMarker);
    if (marker < 0) {
        return std::nullopt;
    }
    const QJsonObject root = QJsonDocument::fromJson(output.mid(marker + qsizetype(sizeof(kOutputMarker)) - 1).trimmed()).object();
    if (!root.value(QLatin1String("versions")).isObject()) {
        return std::nullopt;
    }
    InstalledPackages installed;
    const QJsonObject versions = root.value(QLatin1String("versions")).toObject();
    for (auto it = versions.begin(); it != versions.end(); ++it) {
        const QString key = normalizedPackageName(it.key());
        if (!installed.versions.contains(key)) {
            installed.versions.insert(key, it.value().toString());
            installed.names.insert(key, it.key());
        }
    }
    const QJsonObject environment = root.value(QLatin1String("environment")).toObject();
    for (auto it = environment.begin(); it != environment.end(); ++it) {
        installed.environment.insert(it.key(), it.value().toString());
    }
    const QJsonObject modules = root.value(QLatin1String("modules")).toObject();
    for (auto it = modules.begin(); it != modules.end(); ++it) {
        QStringList distributions;
        for (const QJsonValue& value : it.value().toArray()) {
            distributions.append(value.toString());
        }
        installed.modules.insert(it.key(), distributions);
    }
    return installed;
}

QString syncRequirementsText(const QString& existing, const QList<PackageInfo>& used, const SyncOptions& options) {
    QHash<QString, PackageInfo> usedByKey;
    for (const PackageInfo& package : used) {
        usedByKey.insert(normalizedPackageName(package.name), package);
    }
    const QStringList lines = existing.isEmpty() ? QStringList() : physicalLines(existing);
    QSet<QString> handled;
    QStringList out;
    for (const LogicalLine& logical : logicalLines(lines)) {
        const QStringList block = lines.mid(logical.first, logical.last - logical.first + 1);
        const std::optional<Requirement> requirement = classifyLine(logical.text).requirement;
        if (!requirement) {
            out += block;
            continue;
        }
        handled.insert(requirement->key);
        const auto it = usedByKey.constFind(requirement->key);
        if (it == usedByKey.constEnd()) {
            if (!options.removeUnused) {
                out += block;
            }
        } else if (!requirement->url.isEmpty() || (options.keepExisting && versionSatisfies(it->version, requirement->clauses))) {
            // 網址需求與符合的既有條件原樣保留 / A URL requirement and a matching existing specifier stay as written.
            out += block;
        } else {
            out.append(rewrittenLine(*requirement, it->version, options.policy, block.first()));
        }
    }
    while (!out.isEmpty() && out.last().trimmed().isEmpty()) {
        out.removeLast();
    }
    QList<PackageInfo> added;
    for (const PackageInfo& package : used) {
        if (!handled.contains(normalizedPackageName(package.name))) {
            added.append(package);
        }
    }
    std::sort(added.begin(), added.end(), [](const PackageInfo& left, const PackageInfo& right) {
        return normalizedPackageName(left.name) < normalizedPackageName(right.name);
    });
    for (const PackageInfo& package : std::as_const(added)) {
        out.append(requirementLine(package.name, package.version, options.policy));
    }
    return out.isEmpty() ? QString() : out.join(u'\n') + u'\n';
}

QSet<QString> importedTopLevelModules(const QString& source) {
    static thread_local const QRegularExpression importLine(QStringLiteral(R"re(^\s*import\s+(.+)$)re"));
    static thread_local const QRegularExpression fromLine(QStringLiteral(R"re(^\s*from\s+([A-Za-z_][A-Za-z0-9_]*)[A-Za-z0-9_.]*\s+import\b)re"));
    QSet<QString> modules;
    QString openString;
    for (const QString& line : physicalLines(source)) {
        // 多行字串裡的文字不是程式碼 / Text inside a multi-line string is not code.
        if (!openString.isEmpty()) {
            if (line.contains(openString)) {
                openString.clear();
            }
            continue;
        }
        if (const QRegularExpressionMatch from = fromLine.match(line); from.hasMatch()) {
            modules.insert(from.captured(1));
        } else if (const QRegularExpressionMatch plain = importLine.match(line); plain.hasMatch()) {
            addImportedNames(plain.captured(1), modules);
        }
        openString = openedTripleQuote(line);
    }
    return modules;
}

QSet<QString> localModuleNames(const QStringList& relativePaths) {
    QSet<QString> names;
    for (const QString& path : relativePaths) {
        const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
        if (parts.isEmpty()) {
            continue;
        }
        QString name = parts.size() >= 2 && parts.first() == QLatin1String("src") ? parts.at(1) : parts.first();
        if (name.endsWith(QLatin1String(".py"))) {
            name.chop(3);
        }
        names.insert(name);
    }
    return names;
}

QList<PackageInfo> usedDistributions(const QSet<QString>& imports, const InstalledPackages& installed) {
    QMap<QString, PackageInfo> found;
    for (const QString& module : imports) {
        QStringList distributions = installed.modules.value(module);
        // 沒有對照表（Python 3.9 以前）時，模組名稱常常就是套件名稱 / Without the map (before Python 3.10) the
        // module name is often the distribution name.
        if (distributions.isEmpty() && installed.versions.contains(normalizedPackageName(module))) {
            distributions.append(module);
        }
        for (const QString& distribution : std::as_const(distributions)) {
            const QString key = normalizedPackageName(distribution);
            if (installed.versions.contains(key)) {
                found.insert(key, {installed.names.value(key, distribution), installed.versions.value(key)});
            }
        }
    }
    return found.values();
}

}  // namespace je
