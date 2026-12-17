#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>

namespace je {

/// 外掛倉庫 index.json 裡的一個外掛 / One plugin listed in a repository's index.json.
struct MarketplaceEntry {
    QString id;
    QString name;
    QString version;
    /// 倉庫裡的資料夾（以 / 分隔，不能跳出倉庫）/ The folder in the repository ('/'-separated, never outside it).
    QString path;
    QString description;
    QStringList tags;
};

/// 解析 index.json；格式不對時回傳空值並寫入 error。路徑跳出倉庫（..、絕對路徑）的項目被略過。
/// Parse index.json; nothing, with error set, when it is malformed. Entries whose path leaves the
/// repository (.., absolute paths) are skipped.
std::optional<QList<MarketplaceEntry>> parseMarketplaceIndex(const QByteArray& json, QString* error);

/// 比較版本字串（1.2.10 > 1.2.9；數字段之後的文字依字母序）；回傳負、零或正。
/// Compare version strings (1.2.10 > 1.2.9; text after the numbers compares alphabetically);
/// returns a negative, zero or positive value.
int compareVersions(const QString& left, const QString& right);

/// 先驗證說明檔（id 必須相符），再把外掛資料夾複製到 pluginsDir/<id>；已有的版本整個換掉，失敗時不留半套。
/// Validate the manifest (its id must match), then copy the plugin folder to pluginsDir/<id>; an
/// existing version is replaced as a whole, and a failure leaves nothing half-copied.
bool installPluginFolder(const QString& source, const QString& pluginsDir, const QString& expectedId, QString* error);

/// 刪掉使用者外掛資料夾裡的一個外掛 / Delete one plugin from the user plugin folder.
bool removeInstalledPlugin(const QString& pluginsDir, const QString& id, QString* error);

bool validPluginRepository(const QString& url);

/// 用 git 把外掛倉庫淺層複製或更新到快取資料夾：私有倉庫走使用者的 Git 認證管理員，程式不連結網路函式庫。
/// Shallow-clones or updates a plugin repository into a cache folder with git: private repositories
/// go through the user's Git credential manager, and no network library is linked.
class PluginRepositorySync : public QObject {
    Q_OBJECT

public:
    explicit PluginRepositorySync(QObject* parent = nullptr);
    ~PluginRepositorySync() override;

    void sync(const QString& git, const QString& url, const QString& cacheDir);
    bool isRunning() const;
    void cancel();
    const QList<MarketplaceEntry>& entries() const { return entries_; }

signals:
    void finished(bool ok, const QString& message);

private:
    std::shared_ptr<std::atomic_bool> cancel_;
    QList<MarketplaceEntry> entries_;
};

}  // namespace je
