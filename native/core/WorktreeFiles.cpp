#include "core/WorktreeFiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace je {

namespace {

constexpr qint64 kMaxIncludeBytes = 1024 * 1024;

/// 一段萬用字元，不含 / 與 ** / One segment of wildcards, without '/' or '**'.
QString segmentExpression(const QString& segment) {
    QString expression;
    for (qsizetype at = 0; at < segment.size(); ++at) {
        const QChar c = segment.at(at);
        // ] 緊接在開頭時是字元本身 / A ] right at the start stands for itself.
        const qsizetype first = at + 1 + (segment.mid(at + 1, 1) == u'!' || segment.mid(at + 1, 1) == u'^' ? 1 : 0);
        const qsizetype close = c == u'[' ? segment.indexOf(u']', first + 1) : -1;
        if (c == u'*') {
            expression += QStringLiteral("[^/]*");
        } else if (c == u'?') {
            expression += QStringLiteral("[^/]");
        } else if (close > 0) {
            QString content = segment.sliced(first, close - first);
            content.replace(u'\\', QStringLiteral("\\\\")).replace(u'[', QStringLiteral("\\["));
            expression += (first > at + 1 ? QStringLiteral("(?!/)[^") : QStringLiteral("(?!/)[")) + content + u']';
            at = close;
        } else if (c == u'\\' && at + 1 < segment.size()) {
            expression += QRegularExpression::escape(segment.sliced(++at, 1));
        } else {
            expression += QRegularExpression::escape(QString(c));
        }
    }
    return expression;
}

QRegularExpression whole(const QString& expression, Qt::CaseSensitivity letters) {
    return QRegularExpression(u'^' + expression + u'$', letters == Qt::CaseInsensitive ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::NoPatternOption);
}

QString withoutTrailingSpaces(QString line) {
    while (line.endsWith(u' ') && !line.endsWith(QStringLiteral("\\ "))) {
        line.chop(1);
    }
    return line;
}

bool isLink(const QFileInfo& info) {
    return info.isSymLink() || info.isJunction();
}

/// root 裡的一個路徑，途中沒有任何連結。不能只比對真正的路徑，因為 Qt 不會解開 Windows 的 junction。
/// A path inside root with no link on the way. Comparing real paths is not enough, as Qt does not resolve junctions on Windows.
bool isPlainPath(const QString& root, const QString& path) {
    if (root.isEmpty() || path.isEmpty() || !QDir::isRelativePath(path) || QDir::cleanPath(path) != path || path == QStringLiteral("..") || path.startsWith(QStringLiteral("../"))) {
        return false;
    }
    for (qsizetype slash = path.indexOf(u'/'); slash >= 0; slash = path.indexOf(u'/', slash + 1)) {
        if (isLink(QFileInfo(root + u'/' + path.first(slash)))) {
            return false;
        }
    }
    return !isLink(QFileInfo(root + u'/' + path));
}

void addFile(const QString& root, const QString& path, WorktreeFiles& files) {
    const QFileInfo info(root + u'/' + path);
    if (!isLink(info) && info.isFile()) {
        files.paths.append(path);
        files.bytes += info.size();
    }
}

/// patterns 為空指標時整個資料夾都要 / Without patterns, everything in the folder is wanted.
void addFolder(const GitContext& context, const QString& folder, const IgnorePatterns* patterns, WorktreeFiles& files) {
    const QDir directory(context.root + u'/' + folder);
    for (const QFileInfo& entry : directory.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name)) {
        if (context.cancelled && context.cancelled->load()) {
            return;
        }
        const QString path = folder + u'/' + entry.fileName();
        if (isLink(entry)) {
            continue;
        }
        if (!entry.isDir()) {
            if (patterns == nullptr || patterns->matches(path, false)) {
                addFile(context.root, path, files);
            }
        } else {
            addFolder(context, path, patterns != nullptr && patterns->matches(path, true) ? nullptr : patterns, files);
        }
    }
}

}  // namespace

IgnorePatterns::IgnorePatterns(const QString& text, Qt::CaseSensitivity letters) {
    for (QString line : text.split(u'\n')) {
        line = withoutTrailingSpaces(line.endsWith(u'\r') ? line.chopped(1) : line);
        Rule rule;
        rule.negated = line.startsWith(u'!');
        if (rule.negated) {
            line.remove(0, 1);
        } else if (line.startsWith(u'#')) {
            continue;
        }
        rule.foldersOnly = line.endsWith(u'/');
        if (rule.foldersOnly) {
            line.chop(1);
        }
        const bool anchored = line.contains(u'/');
        rule.names = line.split(u'/', Qt::SkipEmptyParts);
        if (rule.names.isEmpty()) {
            continue;
        }
        QString expression = anchored ? QString() : QStringLiteral("(?:.*/)?");
        for (qsizetype i = 0; i < rule.names.size(); ++i) {
            const QString& name = rule.names.at(i);
            const bool last = i + 1 == rule.names.size();
            if (name == QStringLiteral("**")) {
                expression += last ? QStringLiteral(".+") : QStringLiteral("(?:[^/]+/)*");
            } else {
                expression += segmentExpression(name) + (last ? QString() : QStringLiteral("/"));
            }
            if (anchored) {
                rule.segments.append(whole(segmentExpression(name), letters));
            }
        }
        rule.expression = whole(expression, letters);
        rules_.append(rule);
    }
}

bool IgnorePatterns::decide(const QString& path, bool folder) const {
    const auto found = std::find_if(rules_.crbegin(), rules_.crend(), [&path, folder](const Rule& rule) {
        return (folder || !rule.foldersOnly) && rule.expression.match(path).hasMatch();
    });
    return found != rules_.crend() && !found->negated;
}

bool IgnorePatterns::matches(const QString& path, bool folder) const {
    for (qsizetype slash = path.indexOf(u'/'); slash >= 0; slash = path.indexOf(u'/', slash + 1)) {
        if (decide(path.first(slash), true)) {
            return true;
        }
    }
    return decide(path, folder);
}

bool IgnorePatterns::Rule::reachesInto(const QStringList& folder) const {
    if (negated || segments.isEmpty()) {
        return false;
    }
    if (names.first() == QStringLiteral("**")) {
        return names.size() > 2 && std::any_of(folder.cbegin(), folder.cend(), [this](const QString& part) { return segments.at(1).match(part).hasMatch(); });
    }
    for (qsizetype i = 0; i < folder.size(); ++i) {
        if (i >= names.size()) {
            return false;
        }
        if (names.at(i) == QStringLiteral("**")) {
            return true;
        }
        if (!segments.at(i).match(folder.at(i)).hasMatch()) {
            return false;
        }
    }
    return names.size() > folder.size();
}

IgnorePatterns IgnorePatterns::reachingInto(const QString& folder) const {
    const QStringList parts = folder.split(u'/', Qt::SkipEmptyParts);
    if (std::none_of(rules_.cbegin(), rules_.cend(), [&parts](const Rule& rule) { return rule.reachesInto(parts); })) {
        return {};
    }
    IgnorePatterns inside;
    for (const Rule& rule : rules_) {
        if (rule.negated || rule.reachesInto(parts)) {
            inside.rules_.append(rule);
        }
    }
    return inside;
}

WorktreeFiles filesForNewWorktree(const GitContext& context) {
    WorktreeFiles files;
    QFile include(context.root + u'/' + QLatin1StringView(kWorktreeIncludeFile));
    if (!include.open(QIODevice::ReadOnly)) {
        return files;
    }
    const bool ignoresCase = runGitWorker(context, {"config", "--type=bool", "core.ignorecase"}).data.trimmed() == "true";
    const IgnorePatterns patterns(QString::fromUtf8(include.read(kMaxIncludeBytes)), ignoresCase ? Qt::CaseInsensitive : Qt::CaseSensitive);
    if (patterns.isEmpty()) {
        return files;
    }
    // 整個被忽略的資料夾只列名稱，不必走進 node_modules / A folder that is ignored as a whole is listed by name, without walking node_modules.
    const GitOutput ignored = runGitWorker(context, {"ls-files", "--others", "--ignored", "--exclude-standard", "--directory", "-z"});
    files.error = ignored.ok ? QString() : ignored.error;
    for (const QByteArray& entry : ignored.data.split('\0')) {
        QString path = QString::fromUtf8(entry);
        if (!path.endsWith(u'/')) {
            if (!path.isEmpty() && patterns.matches(path, false)) {
                addFile(context.root, path, files);
            }
            continue;
        }
        path.chop(1);
        if (isLink(QFileInfo(context.root + u'/' + path))) {
            continue;
        }
        if (patterns.matches(path, true)) {
            addFolder(context, path, nullptr, files);
        } else if (const IgnorePatterns inside = patterns.reachingInto(path); !inside.isEmpty()) {
            addFolder(context, path, &inside, files);
        }
    }
    return files;
}

CopiedFiles copyWorktreeFiles(const QString& from, const QString& to, const QStringList& paths, const std::atomic_bool& cancelled) {
    CopiedFiles result;
    const QString source = QFileInfo(from).canonicalFilePath();
    const QString target = QFileInfo(to).canonicalFilePath();
    for (const QString& path : paths) {
        if (cancelled.load()) {
            break;
        }
        const QString original = source + u'/' + path;
        const QString copy = target + u'/' + path;
        if (QFileInfo::exists(copy)) {
            continue;
        }
        if (isPlainPath(source, path) && isPlainPath(target, path) && QDir().mkpath(QFileInfo(copy).absolutePath()) && QFile::copy(original, copy)) {
            ++result.copied;
        } else {
            result.failed.append(path);
        }
    }
    return result;
}

}  // namespace je
