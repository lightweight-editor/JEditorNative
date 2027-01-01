#include "core/McpDiskRename.h"

#include "core/McpProtocol.h"
#include "core/ReplaceInFiles.h"

#include <QCryptographicHash>
#include <QSet>

#include <atomic>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kMaxOriginalAndReplacementBytes = 64 * 1024 * 1024;

struct FileChange {
    QString path;
    PreparedReplacement replacement;
};

bool stillMatches(const QByteArray& original, const QList<LspTextEdit>& edits, const McpCodeTools::Rename& rename, bool isSource) {
    const QString text = QString::fromUtf8(original);
    if (isSource && text != rename.source.text) {
        return false;
    }
    // 其他檔案在查詢期間可能變動，LSP 允許傳回不含版本的編輯。
    // Other files can change during the query. LSP permits edits without document versions.
    const auto lines = QStringView(text).split(u'\n');
    for (const auto& edit : edits) {
        const auto [start, end] = edit.range;
        if (start.line != end.line || lines.value(start.line).mid(start.character, end.character - start.character) != rename.symbol) {
            return false;
        }
    }
    return true;
}

PreparedReplacement prepareFile(const QString& path, const McpCodeTools::Rename& rename) {
    const bool isSource = pathKey(path) == pathKey(rename.source.path);
    auto edits = rename.edits.value(path);
    for (auto& edit : edits) {
        const bool sourceVersionMatches = isSource && edit.version == rename.source.version;
        if (edit.version >= 0 && !sourceVersionMatches) {
            return {};
        }
        edit.version = -1;
    }
    const std::atomic_bool cancelled{false};
    auto prepared = prepareWorkspaceReplacement(path, std::nullopt, edits, cancelled);
    if (prepared.count == 0 || !stillMatches(prepared.original, edits, rename, isSource)) {
        return {};
    }
    return prepared;
}

bool commit(const FileChange& file, const McpCodeTools::Resolve& resolve, bool undo) {
    if (pathKey(resolve(file.path)) != pathKey(file.path)) {
        return false;
    }
    const auto& change = file.replacement;
    const auto expected = undo ? QCryptographicHash::hash(change.bytes, QCryptographicHash::Sha256) : change.diskVersion;
    const std::atomic_bool cancelled{false};
    const std::atomic_bool opened{false};
    return commitReplacement(file.path, expected, undo ? change.original : change.bytes, cancelled, opened);
}

QJsonObject rollback(const QList<FileChange>& files, qsizetype written, const McpCodeTools::Resolve& resolve) {
    QStringList changed;
    while (written > 0) {
        const auto& file = files.at(--written);
        if (!commit(file, resolve, true)) {
            changed.append(file.path);
        }
    }
    return mcpTextResult(changed.isEmpty()
        ? QStringLiteral("Rename cancelled. A file or permission changed, or a file could not be saved. No rename edits remain.")
        : QStringLiteral("Rename interrupted. Check these files, which could not be restored:\n") + changed.join(u'\n'), true);
}

}  // namespace

QJsonObject applyMcpDiskRename(const McpCodeTools::Rename& rename, const McpCodeTools::Resolve& resolve,
                               const std::function<bool()>& mayWrite) {
    QList<FileChange> files;
    QSet<QString> seen;
    qsizetype bytes = 0;
    QStringList paths = rename.edits.keys();
    paths.sort();
    for (const QString& path : std::as_const(paths)) {
        const auto key = pathKey(path);
        if (!mayWrite() || seen.contains(key) || pathKey(resolve(path)) != key) {
            return mcpTextResult(QStringLiteral("Rename cancelled. Check the project paths and permissions."), true);
        }
        seen.insert(key);
        auto prepared = prepareFile(path, rename);
        if (prepared.count == 0) {
            return mcpTextResult(QStringLiteral("Cannot safely rename in %1. Check for changes and write access.").arg(path), true);
        }
        bytes += prepared.original.size() + prepared.bytes.size();
        if (bytes > kMaxOriginalAndReplacementBytes) {
            return mcpTextResult(QStringLiteral("Rename exceeds 64 MiB of original and replacement text."), true);
        }
        files.append({path, std::move(prepared)});
    }
    for (qsizetype i = 0; i < files.size(); ++i) {
        if (!mayWrite() || !commit(files.at(i), resolve, false)) {
            return rollback(files, i, resolve);
        }
    }
    return mcpTextResult(QStringLiteral("Changed %1 files.").arg(files.size()));
}

}  // namespace je
