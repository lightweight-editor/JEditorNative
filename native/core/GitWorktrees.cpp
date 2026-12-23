#include "core/GitWorktrees.h"

#include "core/PullRequests.h"

#include <QDir>
#include <QFileInfo>

namespace je {

QStringList worktreeListArguments() {
    return {QStringLiteral("worktree"), QStringLiteral("list"), QStringLiteral("--porcelain")};
}

QList<GitWorktree> parseWorktrees(const QByteArray& output) {
    static const QString kHeads = QStringLiteral("refs/heads/");
    QList<GitWorktree> worktrees;
    for (const QByteArray& raw : output.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        const QString key = line.section(u' ', 0, 0);
        const QString value = line.section(u' ', 1);
        if (key == QLatin1String("worktree")) {
            GitWorktree worktree;
            worktree.path = QDir::cleanPath(value);
            worktree.main = worktrees.isEmpty();
            worktrees.append(worktree);
        } else if (worktrees.isEmpty()) {
            continue;
        } else if (key == QLatin1String("HEAD")) {
            worktrees.last().head = value;
        } else if (key == QLatin1String("branch")) {
            worktrees.last().branch = value.startsWith(kHeads) ? value.mid(kHeads.size()) : value;
        } else if (key == QLatin1String("bare")) {
            worktrees.last().bare = true;
        } else if (key == QLatin1String("locked")) {
            worktrees.last().locked = true;
            worktrees.last().lockReason = value;
        } else if (key == QLatin1String("prunable")) {
            worktrees.last().missing = true;
        }
    }
    return worktrees;
}

QStringList addWorktreeArguments(const NewWorktree& worktree) {
    if (worktree.path.trimmed().isEmpty() || !validBranchName(worktree.branch) || worktree.start.startsWith(u'-')) {
        return {};
    }
    QStringList arguments{QStringLiteral("worktree"), QStringLiteral("add")};
    if (!worktree.start.isEmpty()) {
        arguments << QStringLiteral("-b") << worktree.branch;
    }
    // -- 之後都是值，資料夾名稱以 - 開頭也不會被當成選項 / Everything after -- is a value, so a folder starting with - is
    // never read as an option.
    return arguments << QStringLiteral("--") << QDir::cleanPath(worktree.path.trimmed())
                     << (worktree.start.isEmpty() ? worktree.branch : worktree.start);
}

QStringList removeWorktreeArguments(const GitWorktree& worktree, bool force) {
    if (worktree.missing) {
        return {QStringLiteral("worktree"), QStringLiteral("prune")};
    }
    QStringList arguments{QStringLiteral("worktree"), QStringLiteral("remove")};
    if (force) {
        arguments << QStringLiteral("--force");
    }
    return arguments << QStringLiteral("--") << worktree.path;
}

QString suggestedWorktreePath(const QString& mainPath, const QString& branch) {
    const QFileInfo main(QDir::cleanPath(mainPath));
    QString suffix;
    for (const QChar c : branch) {
        // 檔名不能有的字元與路徑分隔一律換成 - / Characters a file name cannot have, and separators, become -.
        suffix.append(QStringLiteral("/\\:*?\"<>| ").contains(c) ? QChar(u'-') : c);
    }
    return main.dir().filePath(suffix.isEmpty() ? main.fileName() : main.fileName() + u'-' + suffix);
}

QStringList submoduleListArguments() {
    return {QStringLiteral("submodule"), QStringLiteral("status"), QStringLiteral("--recursive")};
}

// 每行是狀態字元、提交、路徑，已複製的再加上「 (描述)」；路徑可以含空白
// Each line is a state letter, the commit, the path and, once cloned, " (description)"; a path may contain spaces.
QList<GitSubmodule> parseSubmodules(const QByteArray& output) {
    QList<GitSubmodule> submodules;
    for (const QByteArray& raw : output.split('\n')) {
        QString line = QString::fromUtf8(raw);
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
        const qsizetype space = line.indexOf(u' ', 1);
        if (space < 2) {
            continue;
        }
        GitSubmodule submodule;
        const QChar state = line.at(0);
        submodule.state = state == u'-'   ? SubmoduleState::NotCloned
                          : state == u'+' ? SubmoduleState::Moved
                          : state == u'U' ? SubmoduleState::Conflicted
                                          : SubmoduleState::Current;
        submodule.commit = line.mid(1, space - 1);
        submodule.path = line.mid(space + 1);
        const qsizetype open = submodule.path.lastIndexOf(QLatin1String(" ("));
        if (state != u'-' && open > 0 && submodule.path.endsWith(u')')) {
            submodule.description = submodule.path.mid(open + 2).chopped(1);
            submodule.path.truncate(open);
        }
        submodules.append(submodule);
    }
    return submodules;
}

QStringList updateSubmodulesArguments(const QStringList& paths) {
    const QStringList arguments{QStringLiteral("submodule"), QStringLiteral("update"), QStringLiteral("--init"), QStringLiteral("--recursive")};
    return paths.isEmpty() ? arguments : arguments + QStringList{QStringLiteral("--")} + paths;
}

}  // namespace je
