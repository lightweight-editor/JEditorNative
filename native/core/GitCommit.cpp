#include "core/GitCommit.h"

#include <QCoreApplication>
#include <QTemporaryDir>

namespace je {

namespace {

// 每批路徑的命令列長度留在 Windows 32K 上限之內；同步修補的總量也設上限。
// Keep each batch of paths well inside the Windows 32K command line; bound the total sync patch too.
constexpr int kMaxBatchCharacters = 12000;
constexpr int kPathOverhead = 3;
constexpr qsizetype kMaxSyncPatchBytes = 16 * 1024 * 1024;

QString stale() {
    return QCoreApplication::translate("GitCommit", "Changes have moved. Review the selected files and hunks again.");
}

QString overlap() {
    return QCoreApplication::translate("GitCommit", "This file already has different staged changes. Review the index first.");
}

QString tooLarge() {
    return QCoreApplication::translate("GitCommit", "Selected changes are too large to apply safely. Select fewer files.");
}

QStringList diffOptions() {
    return {"--no-ext-diff", "--no-textconv", "--no-renames", "--no-color", "--full-index",
            "--src-prefix=a/", "--dst-prefix=b/"};
}

QStringList diffCommand() {
    return {"--literal-pathspecs", "-c", "core.quotePath=false", "diff"};
}

}  // namespace

GitPatch readGitPatch(const GitContext& context, const QString& path, QString* error) {
    const QStringList args = diffCommand() + diffOptions() +
        QStringList{"--unified=0", "--inter-hunk-context=0", "HEAD", "--", path};
    const auto result = runGitWorker(context, args, {}, kMaxGitPatchBytes);
    const auto patch = result.ok ? parseGitPatch(path, result.data) : GitPatch{};
    if (error) {
        *error = result.ok ? QString() : result.error;
        if (patch.hunks.isEmpty() && error->isEmpty()) {
            *error = QCoreApplication::translate("GitCommit", "Choose a modified text file to move individual changes.");
        }
    }
    return patch;
}

namespace {

// 所有準備工作都在私有索引中進行。失敗、取消及提交勾子拒絕都不應污染原本的暫存區。
// Prepare in a private index. Errors, cancellation and rejecting hooks must leave original staging intact.
class SelectionTransaction {
public:
    SelectionTransaction(GitContext context, const GitCommitRequest& request)
        : real_(std::move(context)), private_(real_), request_(request) {
        private_.environment.insert(QStringLiteral("GIT_INDEX_FILE"), temp_.filePath("index"));
    }

    GitCommitResult run() {
        QByteArray sync;
        if (!temp_.isValid()) {
            result_.output = temp_.errorString();
        } else if (prepare() && indexPatch(sync) && verify(sync) && validateHead() && commit()) {
            finalize(sync);
        }
        if (!result_.ok && result_.output.isEmpty()) {
            result_.output = stale();
        }
        return result_;
    }

private:
    bool fail(const QString& error) {
        result_.output = error;
        return false;
    }

    bool execute(const GitContext& context, const QStringList& arguments, const QByteArray& input = {},
                 QByteArray* data = nullptr) {
        const auto output = runGitWorker(context, arguments, input);
        if (!output.ok) {
            return fail(output.error);
        }
        if (data) {
            *data = output.data;
        }
        return true;
    }

    bool matches(const GitSnapshot& snapshot) const {
        return snapshot.error.isEmpty() && snapshot.status.headOid == request_.head &&
               snapshot.status.branch == request_.branch && snapshot.operation == GitOperation::None;
    }

    bool validateHead() {
        const auto current = readGitSnapshot(real_);
        return matches(current) || fail(stale());
    }

    bool prepare() {
        const auto snapshot = readGitSnapshot(real_);
        if (!matches(snapshot) || (request_.files.isEmpty() && (!request_.amend || request_.stageOnly)) ||
            (!request_.stageOnly && request_.message.trimmed().isEmpty())) {
            return fail(stale());
        }
        const auto base = request_.head.isEmpty() ? QStringLiteral("--empty") : request_.head;
        if (!execute(private_, {"read-tree", base})) {
            return false;
        }
        QHash<QString, GitFileStatus> available;
        for (const auto& file : snapshot.status.files) {
            available.insert(file.path, file);
        }
        QByteArray whole;
        for (const auto& selection : request_.files) {
            const auto file = available.take(selection.path);
            if (file.path.isEmpty() || file.conflicted || file.path.endsWith(u'/')) {
                return fail(stale());
            }
            paths_.append(file.path);
            if (selection.hunks.isEmpty() && selection.fingerprint.isEmpty()) {
                if (!file.originalPath.isEmpty() && file.index != 'C') {
                    whole.append(file.originalPath.toUtf8()).append('\0');
                    paths_.append(file.originalPath);
                }
                whole.append(file.path.toUtf8()).append('\0');
            } else if (!applyHunks(selection)) {
                return false;
            }
        }
        if (!whole.isEmpty() && !execute(private_, {"--literal-pathspecs", "add", "-A", "--pathspec-from-file=-",
                                                    "--pathspec-file-nul"}, whole)) {
            return false;
        }
        paths_.removeDuplicates();
        QByteArray tree;
        if (!verifySelectedPaths() || !execute(private_, {"write-tree"}, {}, &tree)) {
            return false;
        }
        tree_ = QString::fromLatin1(tree.trimmed());
        return true;
    }

    bool verifySelectedPaths() {
        // 即使使用 literal pathspec，檔案變成同名目錄後 git add 仍會遞迴加入其下所有檔案。
        // Even a literal pathspec recurses when a selected file is replaced by a directory.
        QByteArray data;
        if (!execute(private_, {"diff", "--cached", "--name-status", "--no-renames", "-z"}, {}, &data)) {
            return false;
        }
        QSet<QString> pending(paths_.begin(), paths_.end());
        QSet<QString> explicitPaths;
        for (const auto& selection : request_.files) {
            explicitPaths.insert(selection.path);
        }
        const auto fields = data.split('\0');
        for (qsizetype i = 0; i + 1 < fields.size(); i += 2) {
            const auto path = QString::fromUtf8(fields.at(i + 1));
            if (!pending.remove(path) || (!explicitPaths.contains(path) && fields.at(i) != "D")) {
                return fail(stale());
            }
        }
        return pending.isEmpty() || fail(stale());
    }

    bool applyHunks(const GitSelection& selection) {
        QString error;
        const auto patch = readGitPatch(real_, selection.path, &error);
        if (!error.isEmpty() || selection.fingerprint != patch.fingerprint) {
            return fail(stale());
        }
        const auto bytes = patch.selected(selection.hunks);
        return !bytes.isEmpty() && execute(private_, {"apply", "--cached", "--unidiff-zero",
                                                      "--whitespace=nowarn", "-"}, bytes);
    }

    bool checkOverlap(const QStringList& batch) {
        QStringList stagedArgs{"--literal-pathspecs", "diff", "--cached", "--name-only", "--no-renames", "-z"};
        QByteArray staged;
        if (!execute(real_, stagedArgs + QStringList{"--"} + batch, {}, &staged)) {
            return false;
        }
        if (staged.isEmpty()) {
            return true;
        }
        QByteArray touched;
        if (!execute(real_, stagedArgs + QStringList{tree_, "--"} + batch, {}, &touched)) {
            return false;
        }
        const auto paths = staged.split('\0');
        const QSet<QByteArray> protectedPaths(paths.begin(), paths.end());
        for (const auto& path : touched.split('\0')) {
            if (!path.isEmpty() && protectedPaths.contains(path)) {
                return fail(overlap());
            }
        }
        return true;
    }

    bool indexPatch(QByteArray& data) {
        auto args = diffCommand() + diffOptions() + QStringList{"--cached", "--binary", "-R", tree_, "--"};
        for (int pos = 0; pos < paths_.size();) {
            QStringList batch;
            int length = 0;
            do {
                const auto& path = paths_.at(pos++);
                batch.append(path);
                length += static_cast<int>(path.size()) + kPathOverhead;
            } while (pos < paths_.size() && length < kMaxBatchCharacters);
            QByteArray patch;
            if ((!result_.committed && !checkOverlap(batch)) || !execute(real_, args + batch, {}, &patch)) {
                return false;
            }
            if (data.size() + patch.size() > kMaxSyncPatchBytes) {
                return fail(tooLarge());
            }
            data += patch;
        }
        return true;
    }

    bool verify(const QByteArray& sync) {
        return sync.isEmpty() || execute(real_, {"apply", "--cached", "--check", "--whitespace=nowarn", "-"}, sync);
    }

    bool commit() {
        if (request_.stageOnly) {
            return true;
        }
        QStringList args{"commit", "-F", "-"};
        if (request_.amend) {
            args.append("--amend");
        }
        if (request_.signOff) {
            args.append("--signoff");
        }
        QByteArray output;
        if (!execute(private_, args, request_.message.toUtf8(), &output)) {
            // 切換專案而取消的沒有輸出 / One that was cancelled by switching projects has no output.
            result_.rejected = !result_.output.isEmpty();
            return false;
        }
        result_.committed = true;
        result_.output = QString::fromUtf8(output).trimmed();
        // HEAD 已前進，即使使用者切換專案也必須完成原倉庫的索引同步。
        // Once HEAD has advanced, finish synchronization even if the user switches projects.
        real_.cancelled.reset();
        return true;
    }

    bool unchanged(const QByteArray& sync) {
        if (result_.committed) {
            const auto current = readGitSnapshot(real_);
            if (!current.error.isEmpty() || current.status.branch != request_.branch ||
                current.operation != GitOperation::None) {
                return false;
            }
            QByteArray actual;
            if (!execute(real_, {"rev-parse", "HEAD^{tree}"}, {}, &actual) || actual.trimmed() != tree_.toLatin1()) {
                return false;
            }
        }
        QByteArray now;
        return indexPatch(now) && now == sync;
    }

    void finalize(const QByteArray& sync) {
        if (!unchanged(sync) || (!sync.isEmpty() &&
            !execute(real_, {"apply", "--cached", "--whitespace=nowarn", "-"}, sync))) {
            result_.output = result_.committed
                ? QCoreApplication::translate("GitCommit", "Commit created but staging changed. Review the index before pushing.")
                : stale();
            return;
        }
        result_.ok = true;
        if (!result_.committed) {
            return;
        }
        for (const auto& file : request_.files) {
            if (!file.hunks.isEmpty()) {
                auto patch = readGitPatch(real_, file.path, nullptr);
                if (!patch.hunks.isEmpty()) {
                    result_.remaining.append(patch);
                }
            }
        }
    }

    GitContext real_;
    GitContext private_;
    const GitCommitRequest& request_;
    QTemporaryDir temp_;
    QStringList paths_;
    QString tree_;
    GitCommitResult result_;
};

}  // namespace

GitCommitResult applyGitSelection(const GitContext& context, const GitCommitRequest& request) {
    return SelectionTransaction(context, request).run();
}

}  // namespace je
