#include "ui/PluginMarketplaceWidget.h"

#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/PluginCommands.h"
#include "ui/PluginSettingsPages.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

enum Column { kName, kInstalled, kAvailable, kTags, kDescription, kColumns };
constexpr int kIndexRole = Qt::UserRole + 1;
constexpr char kCacheFolder[] = "plugin-cache";

QString installedVersion(const QString& id) {
    for (const PluginInfo& plugin : PluginRegistry::instance().plugins()) {
        if (plugin.id == id && !plugin.builtIn) {
            return plugin.version.isEmpty() ? QStringLiteral("?") : plugin.version;
        }
    }
    return {};
}

}  // namespace

PluginMarketplaceWidget::PluginMarketplaceWidget(QWidget* parent)
    : QWidget(parent), repository_(new QLineEdit(repository(), this)), filter_(new QLineEdit(this)), list_(new QTreeWidget(this)),
      status_(new QLabel(this)), installButton_(new QPushButton(tr("Install / Update"), this)),
      removeButton_(new QPushButton(tr("Remove"), this)), updateAllButton_(new QPushButton(tr("Update All"), this)),
      sync_(new PluginRepositorySync(this)) {
    auto* refreshButton = new QPushButton(tr("Refresh"), this);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Repository:"), this));
    top->addWidget(repository_, 1);
    top->addWidget(refreshButton);
    filter_->setPlaceholderText(tr("Filter by name, tag or description"));
    list_->setColumnCount(kColumns);
    list_->setHeaderLabels({tr("Plugin"), tr("Installed"), tr("Available"), tr("Tags"), tr("Description")});
    list_->setRootIsDecorated(false);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->header()->setSectionResizeMode(kDescription, QHeaderView::Stretch);
    status_->setWordWrap(true);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(installButton_);
    buttons->addWidget(removeButton_);
    buttons->addWidget(updateAllButton_);
    buttons->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(filter_);
    layout->addWidget(list_, 1);
    layout->addLayout(buttons);
    layout->addWidget(status_);
    connect(refreshButton, &QPushButton::clicked, this, &PluginMarketplaceWidget::refresh);
    connect(filter_, &QLineEdit::textChanged, this, &PluginMarketplaceWidget::applyFilter);
    connect(sync_, &PluginRepositorySync::finished, this, &PluginMarketplaceWidget::onSynced);
    connect(installButton_, &QPushButton::clicked, this, [this] { install(selectedEntries()); });
    connect(removeButton_, &QPushButton::clicked, this, &PluginMarketplaceWidget::removeSelected);
    connect(updateAllButton_, &QPushButton::clicked, this, [this] {
        QList<MarketplaceEntry> updates;
        for (const MarketplaceEntry& entry : std::as_const(entries_)) {
            const QString installed = installedVersion(entry.id);
            if (!installed.isEmpty() && compareVersions(entry.version, installed) > 0) {
                updates.append(entry);
            }
        }
        install(updates);
    });
}

QString PluginMarketplaceWidget::repository() {
    return openSettings()->value(QLatin1StringView(kRepositoryKey), QLatin1StringView(kDefaultRepository)).toString();
}

QString PluginMarketplaceWidget::cacheDirectory() const {
    return QFileInfo(openSettings()->fileName()).absolutePath() + u'/' + QLatin1StringView(kCacheFolder);
}

void PluginMarketplaceWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // 第一次看到這一頁才去抓倉庫，沒打開市集就完全不連線
    // The repository is fetched only the first time this page shows; nothing connects otherwise.
    if (!loaded_) {
        loaded_ = true;
        refresh();
    }
}

void PluginMarketplaceWidget::refresh() {
    if (sync_->isRunning()) {
        return;
    }
    const QString url = repository_->text().trimmed();
    openSettings()->setValue(QLatin1StringView(kRepositoryKey), url);
    status_->setText(tr("Fetching %1 with git…").arg(url));
    sync_->sync(gitExecutable(), url, cacheDirectory());
}

void PluginMarketplaceWidget::onSynced(bool ok, const QString& message) {
    if (!ok) {
        entries_.clear();
        populate();
        status_->setText(tr("Could not fetch the plugin repository. Check the URL and that your Git credential manager "
                            "can reach it (private repositories need access).\n%1")
                             .arg(message.left(500)));
        return;
    }
    QFile index(QDir(cacheDirectory()).filePath(QStringLiteral("index.json")));
    QString error;
    const std::optional<QList<MarketplaceEntry>> entries =
        index.open(QIODevice::ReadOnly) ? parseMarketplaceIndex(index.readAll(), &error) : std::nullopt;
    entries_ = entries.value_or(QList<MarketplaceEntry>());
    populate();
    status_->setText(entries ? tr("%n plugin(s) available.", nullptr, static_cast<int>(entries_.size()))
                             : tr("The repository has no valid index.json. %1").arg(error));
}

void PluginMarketplaceWidget::populate() {
    list_->clear();
    for (qsizetype i = 0; i < entries_.size(); ++i) {
        const MarketplaceEntry& entry = entries_[i];
        auto* item = new QTreeWidgetItem(list_);
        item->setText(kName, entry.name);
        item->setText(kInstalled, installedVersion(entry.id));
        item->setText(kAvailable, entry.version);
        item->setText(kTags, entry.tags.join(QStringLiteral(", ")));
        item->setText(kDescription, entry.description);
        item->setData(kName, kIndexRole, static_cast<int>(i));
    }
    for (int column = 0; column < kDescription; ++column) {
        list_->resizeColumnToContents(column);
    }
    applyFilter();
}

void PluginMarketplaceWidget::applyFilter() {
    const QString text = filter_->text().trimmed();
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = list_->topLevelItem(i);
        const bool match = text.isEmpty() || item->text(kName).contains(text, Qt::CaseInsensitive)
                           || item->text(kTags).contains(text, Qt::CaseInsensitive)
                           || item->text(kDescription).contains(text, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

QList<MarketplaceEntry> PluginMarketplaceWidget::selectedEntries() const {
    QList<MarketplaceEntry> result;
    for (const QTreeWidgetItem* item : list_->selectedItems()) {
        result.append(entries_.value(item->data(kName, kIndexRole).toInt()));
    }
    return result;
}

void PluginMarketplaceWidget::install(const QList<MarketplaceEntry>& entries) {
    if (entries.isEmpty()) {
        status_->setText(tr("Nothing to install or update."));
        return;
    }
    QStringList done;
    QStringList failed;
    bool languages = false;
    for (const MarketplaceEntry& entry : entries) {
        QString error;
        if (installPluginFolder(QDir(cacheDirectory()).filePath(entry.path), PluginRegistry::userPluginDirectory(), entry.id, &error)) {
            done.append(entry.name);
        } else {
            failed.append(QStringLiteral("%1: %2").arg(entry.name, error));
        }
    }
    PluginsSettingsPage::reloadPlugins();
    for (const MarketplaceEntry& entry : entries) {
        if (const PluginInfo* plugin = PluginRegistry::instance().plugin(entry.id); plugin != nullptr
            && (!plugin->languages.isEmpty() || !plugin->primaryLanguageServers.isEmpty() || !plugin->languageServers.isEmpty())) {
            languages = true;
        }
    }
    populate();
    status_->setText(failed.isEmpty() ? tr("Installed: %1").arg(done.join(QStringLiteral(", ")))
                                      : tr("Installed: %1\nFailed: %2").arg(done.join(QStringLiteral(", ")), failed.join(u'\n')));
    // 指令、範本、範本片段與配色立即生效；語言要重新啟動語言伺服器才會用到
    // Commands, templates, snippets and schemes apply at once; languages need the servers restarted.
    emit PluginEvents::instance().pluginsChanged(languages);
}

void PluginMarketplaceWidget::removeSelected() {
    const QList<MarketplaceEntry> entries = selectedEntries();
    if (entries.isEmpty()
        || QMessageBox::question(this, tr("Remove Plugins"), tr("Remove %n plugin(s)?", nullptr, static_cast<int>(entries.size())))
               != QMessageBox::Yes) {
        return;
    }
    QStringList failed;
    for (const MarketplaceEntry& entry : entries) {
        QString error;
        if (!removeInstalledPlugin(PluginRegistry::userPluginDirectory(), entry.id, &error)) {
            failed.append(error);
        }
    }
    PluginsSettingsPage::reloadPlugins();
    populate();
    status_->setText(failed.isEmpty() ? tr("Removed.") : failed.join(u'\n'));
    emit PluginEvents::instance().pluginsChanged(true);
}

}  // namespace je
