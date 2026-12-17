#pragma once

#include <QByteArray>
#include <QString>

#include <atomic>
#include <memory>
#include <optional>

class QFileInfo;
class QTemporaryDir;
class QThreadPool;

namespace je {

inline constexpr qint64 kMaxPluginManifestBytes = 1024 * 1024;

/// 快取交換、手動安裝與重新掃描不可同時改動同一份外掛。
/// Cache swaps, local installs and discovery must observe the same committed plugin directory.
QThreadPool* pluginFilePool();
bool validPluginId(const QString& id);
bool validPluginPath(const QString& relative);
bool pluginLink(const QFileInfo& info);
QString pluginChild(const QString& root, const QString& relative);
QByteArray readPluginFile(const QString& path, qint64 limit, QString* error);

/// 手動確認後仍須核對原檔與目標。空的 installedDigest 表示使用者選的是首次安裝。
/// Recheck both manifests after a confirmation. An empty installedDigest means a first install.
struct PluginInstallPlan {
    QString source;
    QString pluginsDir;
    QString id;
    QString name;
    QByteArray sourceDigest;
    QByteArray installedDigest;
    /// 匯入產生的來源必須活到背景安裝完成，即使設定頁已關閉。
    /// Imported sources must survive until installation finishes, even if Settings closes.
    std::shared_ptr<QTemporaryDir> preparedSource = {};
};

std::optional<PluginInstallPlan> planPluginInstall(const QString& source, const QString& pluginsDir,
                                                  const QString& expectedId, QString* error);
bool installPlugin(const PluginInstallPlan& plan, const std::atomic_bool& cancel, QString* error);
bool removePlugin(const QString& pluginsDir, const QString& id, const std::atomic_bool& cancel, QString* error);

/// 佈署和備份必須在相同的檔案系統內，才能以更名完成置換。
/// Stage the new tree and the backup on one volume so publishing only involves renames.
bool replacePluginTree(QTemporaryDir& transaction, const QString& target, QString* error);
bool checkPluginTree(const QString& path, const std::atomic_bool& cancel, QString* error);
bool copyPluginTree(const QString& source, const QString& target, const std::atomic_bool& cancel, QString* error);

}  // namespace je
