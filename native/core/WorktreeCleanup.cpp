#include "core/WorktreeCleanup.h"

#include "core/AgentUsage.h"
#include "core/ClientProcess.h"
#include "core/LaunchRequest.h"
#include "core/LspTypes.h"
#include "core/ProjectLayout.h"
#include "core/RemoteJobs.h"
#include "core/RunningAgents.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <functional>

namespace je {

namespace {

constexpr int kClientTimeoutMs = 30000;
constexpr qsizetype kShownFiles = 200;
constexpr qint64 kCompareBytes = 4 * 1024 * 1024;
constexpr qint64 kSnapshotBytes = 16 * 1024 * 1024;

QStringList lines(const QByteArray& output) {
    return QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts);
}

bool isLink(const QFileInfo& info) {
    return info.isSymLink() || info.isJunction();
}

/// 走過整個資料夾，不經過任何連結 / Walks a whole folder without following any link.
bool walk(const QString& root, const std::atomic_bool& cancelled, const std::function<void(const QFileInfo&)>& found, QDir::SortFlags order = QDir::Unsorted) {
    QStringList pending{root};
    while (!pending.isEmpty()) {
        // 清單先讀完，found 才能刪掉連結 / The listing is complete before found may take a link away.
        const QFileInfoList entries = QDir(pending.takeLast()).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, order);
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

/// 名字本身就說明是工具產生的 / The name alone tells that a tool made it.
bool isToolOutput(const QString& name, bool folder) {
    static const QSet<QString> folders{QStringLiteral("node_modules"), QStringLiteral(".venv"), QStringLiteral("venv"), QStringLiteral("__pycache__"),
                                       QStringLiteral(".tox"), QStringLiteral(".nox"), QStringLiteral(".mypy_cache"), QStringLiteral(".pytest_cache"),
                                       QStringLiteral(".ruff_cache"), QStringLiteral(".cache"), QStringLiteral(".gradle"), QStringLiteral(".next"),
                                       QStringLiteral(".nuxt"), QStringLiteral(".turbo"), QStringLiteral(".parcel-cache"), QStringLiteral("htmlcov")};
    static const QSet<QString> files{QStringLiteral(".coverage"), QStringLiteral(".ds_store"), QStringLiteral("thumbs.db")};
    static const QStringList endings{QStringLiteral(".pyc"), QStringLiteral(".egg-info"), QStringLiteral(".tsbuildinfo")};
    return (folder ? folders : files).contains(name) || std::any_of(endings.cbegin(), endings.cend(), [&name](const QString& ending) { return name.endsWith(ending); });
}

/// 這些名字也常是使用者自己的資料夾，要有證據才算建置產物：旁邊有會產生它的專案檔，或裡面有虛擬環境的設定
/// People use these names for folders of their own too. They count as build output only with evidence: the project file that makes them lies
/// beside them, or a virtual environment's settings lie inside.
bool isBuildFolder(const QDir& root, const QString& path) {
    static const QStringList native{QStringLiteral("CMakeLists.txt"), QStringLiteral("Makefile"), QStringLiteral("meson.build")};
    static const QStringList web{QStringLiteral("package.json")};
    static const QStringList python{QStringLiteral("pyproject.toml"), QStringLiteral("setup.py")};
    static const QStringList dotnet{QStringLiteral("*.csproj"), QStringLiteral("*.fsproj"), QStringLiteral("*.vbproj"), QStringLiteral("*.vcxproj")};
    static const QHash<QString, QStringList> makers{
        {QStringLiteral("build"), native + web + python + QStringList{QStringLiteral("build.gradle"), QStringLiteral("build.gradle.kts")}},
        {QStringLiteral("dist"), web + python},
        {QStringLiteral("out"), web + QStringList{QStringLiteral("CMakeLists.txt")}},
        {QStringLiteral("target"), {QStringLiteral("Cargo.toml"), QStringLiteral("pom.xml"), QStringLiteral("build.sbt")}},
        {QStringLiteral("bin"), dotnet},
        {QStringLiteral("obj"), dotnet},
        {QStringLiteral("coverage"), web}};
    const QFileInfo folder(root.filePath(QDir::cleanPath(path)));
    const QString name = folder.fileName().toLower();
    if (name == QLatin1String("env")) {
        return QFileInfo::exists(folder.filePath() + QStringLiteral("/pyvenv.cfg"));
    }
    const auto maker = makers.constFind(name);
    return maker != makers.cend() && !folder.dir().entryList(*maker, QDir::Files | QDir::Hidden).isEmpty();
}

/// 裝套件、建置或測試時會再產生的；資料夾以 / 結尾。名字含糊的只在整個資料夾都被忽略時才算
/// Made again by installing packages, building or testing. A folder ends in '/'. One with an ambiguous name counts only when all of it is
/// ignored.
bool canBeMadeAgain(const QDir& root, const QString& path) {
    const bool folder = path.endsWith(u'/');
    const QStringList parts = path.toLower().split(u'/', Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if (isToolOutput(parts[i], folder || i + 1 < parts.size())) {
            return true;
        }
    }
    return folder && isBuildFolder(root, path);
}

bool isSameFile(const QString& a, const QString& b) {
    QFile first(a);
    QFile second(b);
    const auto size = first.size();
    if (size < 0 || size != second.size() || size > kCompareBytes || !first.open(QIODevice::ReadOnly) || !second.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto contents = first.read(size + 1);
    return contents.size() == size && contents == second.read(size + 1) && first.error() == QFile::NoError && second.error() == QFile::NoError;
}

/// 暫存在對話框裡，只有摘要。一般大小的檔案也比內容，避免同一秒內寫入等長的設定。
/// Keep only a digest in the dialog. Include small files' contents to catch same-size edits within one clock tick.
struct IgnoredSnapshot {
    QCryptographicHash hash{QCryptographicHash::Sha256};
    qint64 remaining = kSnapshotBytes;
    bool readable = true;

    void add(const QFileInfo& info) {
        hash.addData(info.filePath().toUtf8() + '\0');
        hash.addData(QByteArray::number(info.size()) + '/' + QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + '\0');
        if (isLink(info)) {
            return;
        }
        if (!info.isReadable()) {
            readable = false;
        } else if (info.isFile() && info.size() <= std::min(remaining, kCompareBytes)) {
            QFile file(info.filePath());
            const auto bytes = file.open(QIODevice::ReadOnly) ? file.read(info.size() + 1) : QByteArray();
            readable = readable && file.isOpen() && file.error() == QFile::NoError && bytes.size() == info.size();
            hash.addData(bytes);
            remaining -= info.size();
        }
    }
};

bool inspectIgnored(const GitContext& git, const QString& path, const QString& mainPath, WorktreeVerdict& verdict) {
    const auto ignored = runGitWorker(git, {"-C", path, "ls-files", "--others", "--ignored", "--exclude-standard", "--directory", "-z"});
    if (!ignored.ok) {
        verdict.error = QCoreApplication::translate("WorktreeCleanup", "Could not read the ignored files: %1").arg(ignored.error);
        return false;
    }
    IgnoredSnapshot snapshot;
    QStringList found;
    const QDir here(path);
    const QDir main(mainPath);
    for (const QString& name : QString::fromUtf8(ignored.data).split(QChar(u'\0'), Qt::SkipEmptyParts)) {
        const QFileInfo entry(here.filePath(QDir::cleanPath(name)));
        if (canBeMadeAgain(here, name) || isLink(entry)) {
            continue;
        }
        const QFileInfo original(main.filePath(name));
        if (entry.isFile() && original.isFile() && !isLink(original) && isSameFile(entry.filePath(), original.filePath())) {
            continue;
        }
        found.append(name);
        snapshot.add(entry);
        if (entry.isDir() && !walk(entry.filePath(), *git.cancelled, [&](const QFileInfo& file) { snapshot.add(file); }, QDir::Name)) {
            return false;
        }
        if (!snapshot.readable) {
            verdict.error = QCoreApplication::translate("WorktreeCleanup", "Cannot safely read %1.").arg(name);
            return false;
        }
    }
    std::stable_partition(found.begin(), found.end(), [](const QString& name) { return !name.endsWith(u'/'); });
    verdict.onlyHere = found.first(std::min(found.size(), kShownFiles));
    verdict.ignoredSnapshot = snapshot.hash.result();
    return true;
}

bool inUseBy(const QString& path, const QStringList& folders) {
    const QString here = pathKey(path);
    return std::any_of(folders.cbegin(), folders.cend(), [&here](const QString& folder) {
        const QString key = pathKey(folder);
        return key == here || key.startsWith(here + u'/');
    });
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

QString verifyCleanup(const GitContext& git, const GitWorktree& worktree, const QString& mainPath, const WorktreeVerdict& reviewed) {
    if (reviewed.state != WorktreeVerdict::State::Finished || (!reviewed.base.isEmpty() && !contains(git, reviewed.base, worktree.head))) {
        return QCoreApplication::translate("WorktreeCleanup", "it changed in the meantime");
    }
    WorktreeVerdict current;
    if (!inspectIgnored(git, worktree.path, mainPath, current)) {
        return current.error.isEmpty() ? QStringLiteral("cancelled") : current.error;
    }
    if (current.ignoredSnapshot != reviewed.ignoredSnapshot || current.onlyHere != reviewed.onlyHere) {
        return QCoreApplication::translate("WorktreeCleanup", "Ignored files changed. Refresh and review them before removing the worktree.");
    }
    return {};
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

QStringList activeWorktreeFolders(const QString& open) {
    auto inUse = ProjectInstance::openProjects(QDir(configDirectory()).filePath(QStringLiteral("instances")));
    inUse.append(open);
    for (const auto& agent : AgentScanner(UsageFolders::ofThisComputer()).scan().agents) {
        if (!agent.folder.isEmpty()) {
            inUse.append(agent.folder);
        }
    }
    return inUse;
}

WorktreeVerdict judgeWorktree(const GitContext& git, const GitWorktree& worktree, const QString& mainPath, const std::optional<BranchRequest>& request, const QStringList& inUse) {
    using State = WorktreeVerdict::State;
    WorktreeVerdict verdict;
    if (inUseBy(worktree.path, inUse)) {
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
    if (inspectIgnored(git, worktree.path, mainPath, verdict)) {
        verdict.state = State::Finished;
        verdict.bytes = sizeOf(git);
    }
    return verdict;
}

QString removeWorktree(const GitContext& git, const GitWorktree& worktree, bool force, const WorktreeVerdict* reviewed) {
    const auto failure = [](const GitOutput& output) { return output.error.trimmed().isEmpty() ? QStringLiteral("git") : output.error.trimmed(); };
    const auto access = gitFolderAccess(worktree.path);
    const QWriteLocker lock(access.get());
    if (!worktree.missing) {
        if (inUseBy(worktree.path, activeWorktreeFolders(git.root))) {
            return QCoreApplication::translate("WorktreeCleanup", "In use by an editor or agent");
        }
        // 等待期間可能換到另一個指向同一提交的分支。拆連結以前，連工作樹的身分一起比對。
        // A branch switch can leave HEAD unchanged while we wait. Check the whole worktree before detaching any link.
        const auto listed = runGitWorker(git, worktreeListArguments());
        if (!listed.ok) {
            return failure(listed);
        }
        const auto records = parseWorktrees(listed.data);
        if (worktree.main || worktree.bare || worktree.locked || worktree.head.isEmpty() || isLink(QFileInfo(worktree.path))
            || !records.contains(worktree) || (force && reviewed)) {
            return QCoreApplication::translate("WorktreeCleanup", "it changed in the meantime");
        }
        if (reviewed) {
            const auto problem = verifyCleanup(git, worktree, records.constFirst().path, *reviewed);
            if (!problem.isEmpty()) {
                return problem;
            }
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
    // 另一個工作樹可能在分支位置不變的情況下簽出它。
    // Another worktree may have checked the branch out without moving it.
    const auto listed = runGitWorker(git, worktreeListArguments());
    const auto records = parseWorktrees(listed.data);
    if (!listed.ok || records.isEmpty() || branch.isEmpty() || commit.isEmpty()
        || std::any_of(records.cbegin(), records.cend(), [&](const GitWorktree& entry) { return entry.branch == branch; })) {
        return QCoreApplication::translate("WorktreeCleanup", "it changed in the meantime");
    }
    const GitOutput deleted = runGitWorker(git, {"update-ref", "-d", QStringLiteral("refs/heads/") + branch, commit});
    if (!deleted.ok) {
        return deleted.error.trimmed().isEmpty() ? QStringLiteral("git") : deleted.error.trimmed();
    }
    // 沒有設定過上游的分支沒有這一段 / A branch without an upstream has no such section.
    runGitWorker(git, {"config", "--local", "--remove-section", QStringLiteral("branch.") + branch});
    return {};
}

}  // namespace je
