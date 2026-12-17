#pragma once

#include "core/PluginMarketplace.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QSortFilterProxyModel;

namespace je {

class MarketplaceModel;

/// 設定 › 外掛 › 市集：用 git 取得外掛倉庫，列出外掛並安裝、更新或移除。
/// Settings › Plugins › Marketplace: fetches the plugin repository with git, lists its plugins and
/// installs, updates or removes them.
class PluginMarketplaceWidget : public QWidget {
    Q_OBJECT

public:
    explicit PluginMarketplaceWidget(QWidget* parent = nullptr);

    /// 倉庫網址設定與預設值 / The repository setting and its default.
    static QString repository();
    static constexpr char kRepositoryKey[] = "plugins/repository";
    static constexpr char kDefaultRepository[] = "https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins.git";

protected:
    void showEvent(QShowEvent* event) override;

private:
    void refresh();
    void onSynced(bool ok, const QString& message);
    void setBusy(bool busy);
    void install(const QList<MarketplaceEntry>& entries);
    void removeSelected();
    QList<MarketplaceEntry> selectedEntries() const;
    QString cacheDirectory() const;

    QLineEdit* repository_;
    QLineEdit* filter_;
    QTableView* list_;
    MarketplaceModel* model_;
    QSortFilterProxyModel* proxy_;
    QPushButton* refreshButton_;
    QLabel* status_;
    QPushButton* installButton_;
    QPushButton* removeButton_;
    QPushButton* updateAllButton_;
    PluginRepositorySync* sync_;
    bool loaded_ = false;
};

}  // namespace je
