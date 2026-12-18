#pragma once

#include "core/SettingsTransfer.h"

#include <QString>

#include <atomic>
#include <memory>
#include <optional>

namespace je {

/// PyCharm 的 Settings Repository：把設定匯出檔放在使用者自己複製的 Git 倉庫裡，用 git 推送與拉取。
/// 認證交給 git 與它的認證管理員；編輯器不連網，也不碰任何憑證。只能在工作執行緒呼叫。
/// PyCharm's Settings Repository: keep the settings export in a Git repository the user cloned, pushed and
/// pulled with git. Authentication stays with git and its credential manager; the editor opens no network
/// connection and handles no credentials. Call these on a worker only.
struct SettingsRepositoryResult {
    enum class Problem { None, NotRepository, WriteFailed, NoSettingsFile, InvalidSettings, Git };
    Problem problem = Problem::None;
    /// git 的錯誤訊息（Problem::Git）/ git's error message, for Problem::Git.
    QString detail;
    /// 推送時是否有新的提交；拉取時讀到的設定 / Whether a push made a new commit; the settings a pull read.
    bool committed = false;
    std::optional<SettingsBundle> bundle;
};

inline constexpr char kSettingsRepositoryFile[] = "jeditor-settings.json";

SettingsRepositoryResult pushSettingsRepository(const QString& git, const QString& folder, const QByteArray& encoded,
                                                const std::shared_ptr<std::atomic_bool>& cancelled);
SettingsRepositoryResult pullSettingsRepository(const QString& git, const QString& folder,
                                                const std::shared_ptr<std::atomic_bool>& cancelled);

/// 自動同步（像 JetBrains 的 Settings Sync）：比較本機、倉庫與上次同步時的內容雜湊決定方向。
/// Automatic sync, like JetBrains Settings Sync: the hashes of the local settings, the repository's and the last
/// synced ones decide the direction.
enum class SettingsSyncAction { None, ApplyRemote, Push, KeepLocal };
/// remote 為空表示倉庫還沒有設定檔。kept 是上次同步時使用者保留了目前程式設定後、這台電腦設定的雜湊：
/// 本機仍等於 kept 就當作自上次同步後沒改過，免得把拒絕的差異推回倉庫或每次同步都再問一次。
/// An empty remote means the repository has no settings file yet. kept is the hash of this computer's settings
/// right after a sync in which the user kept the current programs: while the local settings still equal it, they
/// count as unchanged since the last sync, so the declined difference is neither pushed back nor asked again.
SettingsSyncAction decideSettingsSync(const QByteArray& local, const QByteArray& remote, const QByteArray& last,
                                      const QByteArray& kept = {});
QByteArray settingsHash(const QByteArray& encoded);

struct SettingsSyncResult {
    SettingsSyncAction action = SettingsSyncAction::None;
    SettingsRepositoryResult repository;
    /// 同步後雙方一致的雜湊，存起來給下次比較 / The hash both sides agree on after the sync, kept for next time.
    QByteArray synced;
};

/// 只在工作執行緒呼叫：拉取、決定、必要時推送；套用遠端設定交給呼叫者
/// Worker only: pull, decide and push if needed; applying the remote settings is left to the caller.
SettingsSyncResult syncSettingsRepository(const QString& git, const QString& folder, const QByteArray& localEncoded,
                                          const QByteArray& lastHash, const std::shared_ptr<std::atomic_bool>& cancelled,
                                          const QByteArray& keptHash = {});

}  // namespace je
