#include "core/McpFiles.h"

#include "core/LspTypes.h"
#include "core/ProjectLayout.h"
#include "core/WorktreeFiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringTokenizer>

#include <algorithm>

namespace je {

namespace {

constexpr int kDefaultLimit = 200;
constexpr int kMaxLimit = 1000;
constexpr qsizetype kMaxFileSize = 1024 * 1024;
constexpr qsizetype kMaxLineChars = 300;

int limitOf(const QJsonObject& arguments) {
    return std::clamp(arguments.value("limit").toInt(kDefaultLimit), 1, kMaxLimit);
}

}  // namespace

McpFileResult searchMcpFiles(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers, const QJsonObject& arguments,
                             const std::atomic_bool* cancel) {
    const QString query = arguments.value("query").toString();
    if (query.isEmpty()) {
        return {QStringLiteral("The query is empty."), true};
    }
    const int limit = limitOf(arguments);
    QStringList hits;
    for (const QString& relative : files) {
        if (cancel && cancel->load()) {
            return {};
        }
        const auto file = readMcpFile(root, relative, buffers);
        if (file.error || !file.text.contains(query, Qt::CaseInsensitive)) {
            continue;
        }
        int line = 0;
        for (const auto text : QStringView(file.text).tokenize(u'\n')) {
            ++line;
            if (text.contains(query, Qt::CaseInsensitive)) {
                hits.append(QStringLiteral("%1:%2: %3").arg(relative).arg(line).arg(text.trimmed().left(kMaxLineChars)));
                if (hits.size() == limit) {
                    return {hits.join(u'\n')};
                }
            }
        }
    }
    return {hits.isEmpty() ? QStringLiteral("No matches.") : hits.join(u'\n')};
}

QString mcpDiskPath(const QString& root, const QString& input) {
    if (root.isEmpty() || input.isEmpty() || input.contains(QChar::Null)) {
        return {};
    }
    const auto path = QDir::cleanPath(QDir(root).absoluteFilePath(QDir::fromNativeSeparators(input)));
    if (!isInFolder(path, root)) {
        return {};
    }
#ifdef Q_OS_WIN
    if (path.sliced(root.size()).contains(u':')) {
        return {};
    }
#endif
    if (!isPlainWorktreePath(root, QDir(root).relativeFilePath(path))) {
        return {};
    }
    const auto resolved = QFileInfo(path).canonicalFilePath();
    // macOS 的 /tmp 與 /private/tmp 指向同一處。專案下的連結仍由上面的逐層檢查排除。
    // macOS resolves /tmp to /private/tmp. The component check above still rejects links within the project.
    if (resolved.isEmpty() || (!isInFolder(resolved, root) &&
                               !isInFolder(withoutSystemAlias(resolved), withoutSystemAlias(root)))) return {};
    return resolved;
}

McpFileResult readMcpFile(const QString& root, const QString& input, const QHash<QString, QString>& buffers) {
    const McpFileResult tooLarge{QStringLiteral("The file is larger than 1 MiB."), true};
    if (!buffers.isEmpty() && !input.isEmpty()) {
        const auto path = QDir::cleanPath(QDir(root).absoluteFilePath(input));
        if (const auto it = buffers.constFind(pathKey(path)); isInFolder(path, root) && it != buffers.cend()) {
            return it->size() > kMaxFileSize ? tooLarge : McpFileResult{*it};
        }
    }
    const auto path = mcpDiskPath(root, input);
    QFile file(path);
    if (path.isEmpty() || !QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("The path is outside the project or is not a readable file."), true};
    }
    const QByteArray bytes = file.read(kMaxFileSize + 1);
    if (bytes.size() > kMaxFileSize) {
        return tooLarge;
    }
    if (file.error() != QFile::NoError || bytes.contains('\0') || !bytes.isValidUtf8()) {
        return {QStringLiteral("The file is not readable UTF-8 text."), true};
    }
    return {QString::fromUtf8(bytes)};
}

McpFileResult listMcpFiles(const QStringList& files, const QJsonObject& arguments) {
    const int limit = limitOf(arguments);
    const QString filter = arguments.value("filter").toString();
    QStringList matches;
    for (const auto& file : files) {
        if (file.contains(filter, Qt::CaseInsensitive)) {
            matches.append(file);
            if (matches.size() == limit) {
                break;
            }
        }
    }
    return {matches.isEmpty() ? QStringLiteral("No files match.") : matches.join(u'\n')};
}

}  // namespace je
