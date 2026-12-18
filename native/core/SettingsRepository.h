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

}  // namespace je
