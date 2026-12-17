#include "core/GitHistory.h"

namespace je {

AffectedFiles readAffectedFiles(const GitContext& context, const QString& hash) {
    AffectedFiles files;
    const auto result = runGitWorker(context, {"show", "--diff-merges=first-parent", "--root", "--name-status",
                                               "--no-color", "--find-renames", "--format=", "-z", hash, "--"});
    if (!result.ok) {
        files.error = result.error;
        return files;
    }
    // 檔名可以有 Tab 或換行，只有 NUL 是可靠的分隔符號。改名與複製另有來源路徑。
    // A path can contain tabs and newlines. Use NUL separators, retaining both paths for renames and copies.
    const auto fields = result.data.split('\0');
    for (qsizetype i = 0; i + 1 < fields.size();) {
        const auto kind = fields.at(i++).trimmed().left(1);
        const bool renamed = kind == "R" || kind == "C";
        const auto old = renamed ? QString::fromUtf8(fields.at(i++)) : QString();
        if (i >= fields.size() || fields.at(i).isEmpty()) {
            break;
        }
        const auto path = QString::fromUtf8(fields.at(i++));
        const auto title = renamed ? old + QStringLiteral(" → ") + path : path;
        files.labels.append(QString::fromLatin1(kind) + QStringLiteral("  ") + title);
        files.paths.append(path);
        files.oldPaths.append(old);
    }
    return files;
}

}  // namespace je
