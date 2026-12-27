#include "core/WorktreeCleanup.h"

#include "core/ClientProcess.h"
#include "core/LspTypes.h"
#include "core/ProjectLayout.h"
#include "core/RemoteJobs.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <functional>

namespace je {

namespace {

constexpr int kClientTimeoutMs = 30000;
constexpr qsizetype kShownFiles = 200;
constexpr qint64 kCompareBytes = 4 * 1024 * 1024;

QStringList lines(const QByteArray& output) {
    return QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts);
}

bool isLink(const QFileInfo& info) {
    return info.isSymLink() || info.isJunction();
}

/// 走過整個資料夾，不經過任何連結 / Walks a whole folder without following any link.
bool walk(const QString& root, const std::atomic_bool& cancelled, const std::function<void(const QFileInfo&)>& found) {
    QStringList pending{root};
    while (!pending.isEmpty()) {
        // 清單先讀完，found 才能刪掉連結 / The listing is complete before found may take a link away.
        const QFileInfoList entries = QDir(pending.takeLast()).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Unsorted);
        for (const QFileInfo& entry : entries) {
            if (cancelled.load()) {
                return false;
            }
            found(entry);
            if (entry.isDir() && !isLink(entry)) {
                pending.append(entry.filePath());
            }
        }
    }
    return true;
}

/// 裝套件、建置或測試時會再產生的 / Made again by installing packages, building or testing.
bool canBeMadeAgain(const QString& path) {
    static const QSet<QString> names{QStringLiteral("node_modules"), QStringLiteral(".venv"), QStringLiteral("venv"), QStringLiteral("env"), QStringLiteral("__pycache__"),
                                     QStringLiteral("build"), QStringLiteral("dist"), QStringLiteral("out"), QStringLiteral("target"), QStringLiteral("bin"), QStringLiteral("obj"),
                                     QStringLiteral(".tox"), QStringLiteral(".nox"), QStringLiteral(".mypy_cache"), QStringLiteral(".pytest_cache"), QStringLiteral(".ruff_cache"),
                                     QStringLiteral(".cache"), QStringLiteral(".gradle"), QStringLiteral(".next"), QStringLiteral(".nuxt"), QStringLiteral(".turbo"),
                                     QStringLiteral(".parcel-cache"), QStringLiteral("coverage"), QStringLiteral("htmlcov"), QStringLiteral(".coverage"),
                                     QStringLiteral(".ds_store"), QStringLiteral("thumbs.db")};
    static const QStringList endings{QStringLiteral(".pyc"), QStringLiteral(".egg-info"), QStringLiteral(".tsbuildinfo")};
    const QStringList parts = path.toLower().split(u'/', Qt::SkipEmptyParts);
    return std::any_of(parts.cbegin(), parts.cend(), [](const QString& part) {
        return names.contains(part) || std::any_of(endings.cbegin(), endings.cend(), [&part](const QString& ending) { return part.endsWith(ending); });
    });
}

bool isSameFile(const QString& a, const QString& b) {
    QFile first(a);
    QFile second(b);
    return first.size() == second.size() && first.size() <= kCompareBytes && first.open(QIODevice::ReadOnly) && second.open(QIODevice::ReadOnly) && first.readAll() == second.readAll();
}

QStringList filesOnlyHere(const GitContext& git, const QString& mainPath) {
    const GitOutput ignored = runGitWorker(git, {"ls-files", "--others", "--ignored", "--exclude-standard", "--directory", "-z"});
    QStringList found;
    const QDir here(git.root);
    const QDir main(mainPath);
    for (const QString& path : QString::fromUtf8(ignored.data).split(QChar(u'\0'), Qt::SkipEmptyParts)) {
        // 複製過來而沒有改過的檔案，主要的工作樹裡還有 / A file that was copied here and never changed is still in the main worktree.
        const bool isKept = canBeMadeAgain(path) || isLink(QFileInfo(here.filePath(path))) || (!path.endsWith(u'/') && isSameFile(here.filePath(path), main.filePath(path)));
        if (!isKept) {
            found.append(path);
        }
    }
    std::stable_partition(found.begin(), found.end(), [](const QString& path) { return !path.endsWith(u'/'); });
    return found.first(std::min(found.size(), kShownFiles));
}

qint64 sizeOf(const GitContext& git) {
    qint64 bytes = 0;
    walk(git.root, *git.cancelled, [&bytes](const QFileInfo& entry) { bytes += entry.isFile() && !isLink(entry) ? entry.size() : 0; });
    return bytes;
}

bool contains(const GitContext& git, const QString& whole, const QString& commit) {
    return runGitWorker(git, {"merge-base", "--is-ancestor", commit, whole}).ok;
}

/// 主要分支裡已經有這個提交的那一個 / The main branch that has this commit already.
QString baseWith(const GitContext& git, const QString& commit, const QString& own) {
    const GitOutput refs = runGitWorker(git, {"for-each-ref", "--format=%(refname:short)%09%(symref:short)", "refs/remotes/origin/HEAD", "refs/heads/main", "refs/heads/master",
                                              "refs/remotes/origin/main", "refs/remotes/origin/master"});
    QStringList bases;
    for (const QString& line : lines(refs.data)) {
        const QString target = line.section(u'\t', 1);
        bases.append(target.isEmpty() ? line.section(u'\t', 0, 0) : target);
    }
    bases.removeDuplicates();
    const auto found = std::find_if(bases.cbegin(), bases.cend(), [&](const QString& base) { return base != own && contains(git, base, commit); });
    return found == bases.cend() ? QString() : *found;
}

/// 剛開的分支也「在主要分支裡」，但還沒做過任何事 / A new branch is "in the main branch" as well, but nothing was done on it yet.
bool hasOwnCommits(const GitContext& git, const QString& branch) {
    const QStringList entries = lines(runGitWorker(git, {"reflog", "show", "--format=%gs", QStringLiteral("refs/heads/") + branch, "--"}).data);
    return std::any_of(entries.cbegin(), entries.cend(), [](const QString& entry) {
        return entry.startsWith(u"commit") || entry.startsWith(u"cherry-pick") || entry.startsWith(u"rebase") || entry.startsWith(u"revert") || entry.startsWith(u"am");
    });
}

ClientReply ask(const RequestClient& client, const GitContext& git, const QStringList& arguments) {
    RunCommand command;
    command.program = client.command.first();
    command.arguments = client.command.mid(1) + arguments;
    command.workingDirectory = git.root;
    command.environment = forgeEnvironment(QProcessEnvironment::systemEnvironment());
    return runClient(command, {}, {kMaxPullRequestOutput, kClientTimeoutMs}, [&git] { return git.cancelled->load(); });
}

}  // namespace

std::optional<RequestClient> findRequestClient(const GitContext& git) {
    const std::optional<Forge> forge = forgeOfRemotes(runGitWorker(git, {"remote", "-v"}).data);
    const QString program = forge ? trustedClient(*forge == Forge::GitLab ? QStringLiteral("glab") : QStringLiteral("gh"), QProcessEnvironment::systemEnvironment(), git.root) : QString();
    return program.isEmpty() ? std::nullopt : std::make_optional(RequestClient{*forge, {program}});
}

std::optional<BranchRequest> readBranchRequest(const RequestClient& client, const GitContext& git, const QString& branch) {
    const bool gitLab = client.forge == Forge::GitLab;
    const QStringList arguments = gitLab ? branchMergeRequestsArguments(branch) : branchPullRequestsArguments(branch);
    if (arguments.isEmpty()) {
        return std::nullopt;
    }
    const ClientReply reply = ask(client, git, arguments);
    QList<BranchRequest> requests = reply.end == ClientReply::End::Exited && reply.code == 0 ? (gitLab ? parseBranchMergeRequests(reply.output) : parseBranchPullRequests(reply.output))
                                                                                             : QList<BranchRequest>();
    // 自己的分叉開的 PR，提交在本機；別人分叉裡同名分支的不在 / The commit of a pull request from the user's own fork is here, that of a stranger's is not.
    requests.removeIf([&git](const BranchRequest& each) {
        return each.fromFork && !runGitWorker(git, {"cat-file", "-e", each.commit + QStringLiteral("^{commit}")}).ok;
    });
    const auto rank = [](const BranchRequest& each) { return each.state == u"OPEN" ? 0 : each.state == u"MERGED" ? 1 : 2; };
    const auto best = std::min_element(requests.begin(), requests.end(), [&rank](const BranchRequest& a, const BranchRequest& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.number > b.number;
    });
    if (best == requests.end()) {
        return std::nullopt;
    }
    if (gitLab && best->state == u"OPEN") {
        best->checks = parsePipelineState(ask(client, git, mergeRequestPipelinesArguments(best->number)).output);
    }
    best->hasLaterCommits = best->state == u"MERGED" && !contains(git, best->commit, QStringLiteral("refs/heads/") + branch);
    return *best;
}

WorktreeVerdict judgeWorktree(const GitContext& git, const GitWorktree& worktree, const QString& mainPath, const std::optional<BranchRequest>& request, const QStringList& inUse) {
    using State = WorktreeVerdict::State;
    WorktreeVerdict verdict;
    const QString here = pathKey(worktree.path);
    if (std::any_of(inUse.cbegin(), inUse.cend(), [&here](const QString& folder) { return pathKey(folder) == here || pathKey(folder).startsWith(here + u'/'); })) {
        verdict.state = State::InUse;
        return verdict;
    }
    if (worktree.locked || worktree.branch.isEmpty()) {
        verdict.state = worktree.locked ? State::Locked : State::Detached;
        return verdict;
    }
    // 使用者可能設定了不顯示未追蹤的檔案，這裡一定要看 / The user may have turned untracked files off, but here they always count.
    const GitOutput status = runGitWorker(git, {"status", "--porcelain", "--untracked-files=normal", "--ignore-submodules=none"});
    if (!status.ok || !status.data.trimmed().isEmpty()) {
        verdict.state = status.ok ? State::Changed : State::Unreadable;
        verdict.error = status.error;
        return verdict;
    }
    const bool isMerged = request && request->state == u"MERGED";
    if (!isMerged || (worktree.head != request->commit && !contains(git, request->commit, worktree.head))) {
        verdict.base = baseWith(git, worktree.head, worktree.branch);
        if (verdict.base.isEmpty()) {
            verdict.state = isMerged ? State::MoreCommits : State::NotMerged;
            return verdict;
        }
        if (!isMerged && !hasOwnCommits(git, worktree.branch)) {
            verdict.state = State::Untouched;
            return verdict;
        }
    }
    verdict.state = State::Finished;
    verdict.bytes = sizeOf(git);
    verdict.onlyHere = filesOnlyHere(git, mainPath);
    return verdict;
}

QString removeWorktree(const GitContext& git, const GitWorktree& worktree, bool force) {
    const auto failure = [](const GitOutput& output) { return output.error.trimmed().isEmpty() ? QStringLiteral("git") : output.error.trimmed(); };
    const auto access = gitFolderAccess(worktree.path);
    const QWriteLocker lock(access.get());
    if (!worktree.missing) {
        // 等待期間可能換到另一個指向同一提交的分支。拆連結以前，連工作樹的身分一起比對。
        // A branch switch can leave HEAD unchanged while we wait. Check the whole worktree before detaching any link.
        const auto listed = runGitWorker(git, worktreeListArguments());
        if (!listed.ok) {
            return failure(listed);
        }
        if (worktree.main || worktree.bare || worktree.locked || worktree.head.isEmpty() || isLink(QFileInfo(worktree.path))
            || !parseWorktrees(listed.data).contains(worktree)) {
            return QCoreApplication::translate("WorktreeCleanup", "it changed in the meantime");
        }
        if (!force) {
            const GitOutput status = runGitWorker(git, {"-C", worktree.path, "status", "--porcelain", "--untracked-files=normal", "--ignore-submodules=none"});
            if (!status.ok || !status.data.trimmed().isEmpty()) {
                return status.ok ? QString::fromUtf8(status.data.trimmed()) : failure(status);
            }
        }
        QStringList kept;
        const bool complete = walk(worktree.path, *git.cancelled, [&kept](const QFileInfo& entry) {
            // rmdir 只拿掉連結本身 / rmdir takes away only the link itself.
            if (entry.isJunction() && !QDir().rmdir(entry.filePath())) {
                kept.append(QDir::toNativeSeparators(entry.filePath()));
            }
        });
        if (!complete || !kept.isEmpty()) {
            return complete ? kept.join(u'\n') : QStringLiteral("cancelled");
        }
    }
    const GitOutput removed = runGitWorker(git, removeWorktreeArguments(worktree, force));
    return removed.ok ? QString() : failure(removed);
}

QString deleteFinishedBranch(const GitContext& git, const QString& branch, const QString& commit) {
    const GitOutput deleted = runGitWorker(git, {"update-ref", "-d", QStringLiteral("refs/heads/") + branch, commit});
    if (!deleted.ok) {
        return deleted.error.trimmed();
    }
    // 沒有設定過上游的分支沒有這一段 / A branch without an upstream has no such section.
    runGitWorker(git, {"config", "--local", "--remove-section", QStringLiteral("branch.") + branch});
    return {};
}

}  // namespace je
