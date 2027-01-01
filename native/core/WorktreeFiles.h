#pragma once

#include "core/GitWorker.h"

#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace je {

/// root 裡的相對路徑，途中沒有任何連結。Qt 在 Windows 上不會解開 junction，不能只比對標準路徑。
/// A relative path with no links along the way. Qt's canonical paths can still cross junctions on Windows.
bool isPlainWorktreePath(const QString& root, const QString& path);

/// .gitignore 語法的規則，後面的優先。git 只能用自己的 .gitignore 判斷，這裡要用另一個檔案的規則。
/// Rules in .gitignore syntax, where later ones win. Git only judges by its own .gitignore files, while this takes the rules of another file.
class IgnorePatterns {
public:
    IgnorePatterns() = default;
    /// 大小寫要不要緊由倉庫的 core.ignorecase 決定，不是由作業系統 / Whether case matters is up to the repository's core.ignorecase, not the system.
    explicit IgnorePatterns(const QString& text, Qt::CaseSensitivity letters);

    bool isEmpty() const { return rules_.isEmpty(); }
    /// 路徑相對於規則所在的資料夾，以 / 分隔；上層資料夾符合也算
    /// The path is relative to the folder of the rules, with '/'. A match of a folder above counts too.
    bool matches(const QString& path, bool folder) const;
    /// 只留下指名這個資料夾裡面東西的規則，沒有時是空的。像 .env 這種到處都符合的不算，免得整個 node_modules 都要找
    /// Only the rules that name something inside this folder, or none. One that matches anywhere, such as .env, does not count, or all
    /// of node_modules would have to be searched.
    IgnorePatterns reachingInto(const QString& folder) const;

private:
    struct Rule {
        QRegularExpression expression;
        /// 有路徑的規則依 / 分段 / The parts of a rule with a path.
        QList<QRegularExpression> segments;
        QStringList names;
        bool negated = false;
        bool foldersOnly = false;

        bool reachesInto(const QStringList& folder) const;
    };
    bool decide(const QString& path, bool folder) const;

    QList<Rule> rules_;
};

/// 專案根目錄裡這個檔案列出新工作樹也要有的檔案 / This file in the project root names the files that a new worktree needs too.
inline constexpr char kWorktreeIncludeFile[] = ".worktreeinclude";

struct WorktreeFiles {
    /// 相對於工作樹，以 / 分隔 / Relative to the worktree, with '/'.
    QStringList paths;
    qint64 bytes = 0;
    QString error;
};

/// 符合 .worktreeinclude 而且被 Git 忽略的檔案；連結不算。會執行 git，只能在工作執行緒呼叫。
/// The files that match .worktreeinclude and that Git ignores, without links. Runs git: workers only.
WorktreeFiles filesForNewWorktree(const GitContext& context);

struct CopiedFiles {
    int copied = 0;
    QStringList failed;
};
/// 複製到新的工作樹：不覆寫已有的檔案，也不經過任何連結離開兩邊的資料夾
/// Copies into the new worktree. Existing files are kept, and no link can lead out of either folder.
CopiedFiles copyWorktreeFiles(const QString& from, const QString& to, const QStringList& paths, const std::atomic_bool& cancelled);

}  // namespace je
