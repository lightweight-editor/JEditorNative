#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

namespace je {

/// GitHub 上最新的正式版 / The latest release on GitHub.
struct ReleaseInfo {
    /// 不含開頭的 v，例如 0.1.0.73 / Without the leading v, such as 0.1.0.73.
    QString version;
    QUrl page;
};

/// 發行版的版本是四段（最後一段是建置編號）；自己從原始碼建置的只有三段，不檢查更新。
/// A released build's version has four parts, the last being the build number. A build from source has three and does
/// not look for updates.
bool isReleaseVersion(const QString& version);
bool isNewerVersion(const QString& candidate, const QString& current);

/// 讀取 GitHub 的 releases/latest 回應；預先發行版、草稿或不在本倉庫的連結都不接受
/// Read GitHub's releases/latest answer. Prereleases, drafts and links outside this repository are refused.
std::optional<ReleaseInfo> parseLatestRelease(const QByteArray& json);

/// 查詢最新版的 curl 參數（不含 curl 本身）：只走 HTTPS，不送任何關於使用者或專案的資料
/// The curl arguments (without curl itself): HTTPS only, sending nothing about the user or the project.
QStringList updateCheckArguments();
qint64 updateCheckMaxBytes();

}  // namespace je
