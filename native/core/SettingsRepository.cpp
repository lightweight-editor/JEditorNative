#include "core/SettingsRepository.h"

#include "core/GitWorker.h"
#include "core/LspTypes.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace je {

namespace {

constexpr int kMaxErrorChars = 400;

GitContext context(const QString& git, const QString& folder, const std::shared_ptr<std::atomic_bool>& cancelled) {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // 不在終端機等密碼；需要登入時交給 git 的認證管理員 / Never wait for a terminal password; sign-in goes to git's credential manager.
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    return {git, folder, QDir(folder).filePath(QStringLiteral(".git")), environment, cancelled};
}

using Problem = SettingsRepositoryResult::Problem;

SettingsRepositoryResult failure(const GitOutput& output) {
    const QString message = output.error.isEmpty() ? QString::fromUtf8(output.data).trimmed() : output.error;
    return {Problem::Git, message.left(kMaxErrorChars)};
}

// 只接受工作樹的最上層，避免把設定寫進別的倉庫的子資料夾
// Accept only the top of a work tree, so the settings never land in a subfolder of some other repository.
// git 回報解析過連結的路徑，用 pathKey 比較，macOS 的 /var 與 /private/var 才算同一處
// git resolves links, so compare keys: on macOS /var and /private/var are the same place.
bool isRepositoryRoot(const GitContext& git, const QString& folder) {
    const GitOutput top = runGitWorker(git, {QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel")});
    return top.ok && pathKey(QString::fromUtf8(top.data).trimmed()).compare(pathKey(folder), Qt::CaseInsensitive) == 0;
}

}  // namespace

SettingsRepositoryResult pushSettingsRepository(const QString& git, const QString& folder, const QByteArray& encoded,
                                                const std::shared_ptr<std::atomic_bool>& cancelled) {
    const GitContext repo = context(git, folder, cancelled);
    if (!isRepositoryRoot(repo, folder)) {
        return {Problem::NotRepository};
    }
    QSaveFile file(QDir(folder).filePath(QLatin1String(kSettingsRepositoryFile)));
    if (!file.open(QIODevice::WriteOnly) || file.write(encoded) != encoded.size() || !file.commit()) {
        return {Problem::WriteFailed, file.errorString()};
    }
    if (const GitOutput add = runGitWorker(repo, {QStringLiteral("add"), QStringLiteral("--"), QLatin1String(kSettingsRepositoryFile)}); !add.ok) {
        return failure(add);
    }
    const GitOutput staged = runGitWorker(repo, {QStringLiteral("diff"), QStringLiteral("--cached"), QStringLiteral("--quiet")});
    SettingsRepositoryResult result;
    if (!staged.ok) {
        const GitOutput commit = runGitWorker(repo, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("Update JEditor Native settings"),
                                                     QStringLiteral("--"), QLatin1String(kSettingsRepositoryFile)});
        if (!commit.ok) {
            return failure(commit);
        }
        result.committed = true;
    }
    const GitOutput push = runGitWorker(repo, {QStringLiteral("push")});
    return push.ok ? result : failure(push);
}

SettingsRepositoryResult pullSettingsRepository(const QString& git, const QString& folder,
                                                const std::shared_ptr<std::atomic_bool>& cancelled) {
    const GitContext repo = context(git, folder, cancelled);
    if (!isRepositoryRoot(repo, folder)) {
        return {Problem::NotRepository};
    }
    // 剛建立、還沒有任何分支的遠端沒有東西可拉 / A new remote with no branch yet has nothing to pull.
    const GitOutput heads = runGitWorker(repo, {QStringLiteral("ls-remote"), QStringLiteral("--heads"), QStringLiteral("origin")});
    if (!heads.ok) {
        return failure(heads);
    }
    if (heads.data.trimmed().isEmpty()) {
        return {Problem::NoSettingsFile};
    }
    if (const GitOutput pull = runGitWorker(repo, {QStringLiteral("pull"), QStringLiteral("--ff-only")}); !pull.ok) {
        return failure(pull);
    }
    QFile file(QDir(folder).filePath(QLatin1String(kSettingsRepositoryFile)));
    if (file.size() > kMaxSettingsExport || !file.open(QIODevice::ReadOnly)) {
        return {Problem::NoSettingsFile};
    }
    auto bundle = decodeSettings(file.read(kMaxSettingsExport + 1));
    if (!bundle) {
        return {Problem::InvalidSettings};
    }
    return {Problem::None, {}, false, std::move(bundle)};
}

SettingsSyncAction decideSettingsSync(const QByteArray& localHash, const QByteArray& remote, const QByteArray& last,
                                      const QByteArray& kept) {
    const QByteArray& local = !kept.isEmpty() && localHash == kept && !last.isEmpty() ? last : localHash;
    if (remote.isEmpty()) {
        return SettingsSyncAction::Push;
    }
    if (remote == local) {
        return SettingsSyncAction::None;
    }
    // 這台電腦第一次同步：採用倉庫的設定，就像在新電腦登入後取得設定
    // This computer's first sync: take the repository's settings, like signing in on a new computer.
    if (last.isEmpty() || local == last) {
        return SettingsSyncAction::ApplyRemote;
    }
    // 兩邊都改了：保留這台電腦的設定並推送，免得默默丟掉剛做的修改
    // Both changed: keep this computer's settings and push them, so a change just made is never dropped silently.
    return remote == last ? SettingsSyncAction::Push : SettingsSyncAction::KeepLocal;
}

QByteArray settingsHash(const QByteArray& encoded) {
    return QCryptographicHash::hash(encoded, QCryptographicHash::Sha256).toHex();
}

SettingsSyncResult syncSettingsRepository(const QString& git, const QString& folder, const QByteArray& localEncoded,
                                          const QByteArray& lastHash, const std::shared_ptr<std::atomic_bool>& cancelled,
                                          const QByteArray& keptHash) {
    SettingsSyncResult result;
    result.repository = pullSettingsRepository(git, folder, cancelled);
    using Problem = SettingsRepositoryResult::Problem;
    if (result.repository.problem != Problem::None && result.repository.problem != Problem::NoSettingsFile) {
        return result;
    }
    const QByteArray local = settingsHash(localEncoded);
    const QByteArray remote = result.repository.bundle ? settingsHash(encodeSettings(*result.repository.bundle)) : QByteArray();
    result.action = decideSettingsSync(local, remote, lastHash, keptHash);
    if (result.action == SettingsSyncAction::Push || result.action == SettingsSyncAction::KeepLocal) {
        const auto bundle = std::move(result.repository.bundle);
        result.repository = pushSettingsRepository(git, folder, localEncoded, cancelled);
        result.synced = result.repository.problem == Problem::None ? local : QByteArray();
        result.repository.bundle = bundle;
        return result;
    }
    // None 時遠端等於（視為沒改過的）本機；兩種情況都記下遠端的雜湊 / With None the remote equals the local settings
    // (or the kept ones, which count as unchanged); either way the remote's hash is the one to keep.
    result.synced = remote;
    return result;
}

}  // namespace je
