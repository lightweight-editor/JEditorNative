#include "ui/PluginMarketplaceWidget.h"

#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/PluginCommands.h"
#include "ui/PluginJobs.h"

#include <QAbstractTableModel>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QVBoxLayout>

namespace je {

namespace {

enum Column { kName, kInstalled, kAvailable, kTags, kDescription, kColumns };
constexpr char kCacheFolder[] = "plugin-cache";
constexpr int kStatusLimit = 500;

}  // namespace

class MarketplaceModel final : public QAbstractTableModel {
public:
    explicit MarketplaceModel(QObject* parent) : QAbstractTableModel(parent) {
        refreshInstalled();
        connect(&PluginEvents::instance(), &PluginEvents::pluginsChanged, this, &MarketplaceModel::refreshInstalled);
    }

    void refreshInstalled() {
        installed_.clear();
        for (const auto& plugin : PluginRegistry::instance().plugins()) {
            if (!plugin.builtIn) {
                installed_.insert(plugin.id, plugin.version.isEmpty() ? QStringLiteral("?") : plugin.version);
            }
        }
        if (!entries_.isEmpty()) {
            emit dataChanged(index(0, kInstalled), index(rowCount() - 1, kInstalled));
        }
    }

    void setEntries(const QList<MarketplaceEntry>& entries) {
        beginResetModel();
        entries_ = entries;
        endResetModel();
    }

    QList<MarketplaceEntry> updates() const {
        QList<MarketplaceEntry> result;
        for (const auto& entry : entries_) {
            const auto installed = installed_.value(entry.id);
            if (!installed.isEmpty() && compareVersions(entry.version, installed) > 0) {
                result.append(entry);
            }
        }
        return result;
    }

    const MarketplaceEntry& entry(int row) const { return entries_.at(row); }
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : static_cast<int>(entries_.size()); }
    int columnCount(const QModelIndex& parent) const override { return parent.isValid() ? 0 : kColumns; }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
            return {};
        }
        const QStringList labels{tr("Plugin"), tr("Installed"), tr("Available"), tr("Tags"), tr("Description")};
        return labels.value(section);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= entries_.size() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
            return {};
        }
        const auto& value = entry(index.row());
        switch (index.column()) {
        case kName:
            return value.name;
        case kInstalled:
            return installed_.value(value.id);
        case kAvailable:
            return value.version;
        case kTags:
            return value.tags.join(QStringLiteral(", "));
        case kDescription:
            return value.description;
        default:
            return {};
        }
    }

private:
    QHash<QString, QString> installed_;
    QList<MarketplaceEntry> entries_;
};

PluginMarketplaceWidget::PluginMarketplaceWidget(QWidget* parent)
    : QWidget(parent), repository_(new QLineEdit(repository(), this)), filter_(new QLineEdit(this)),
      list_(new QTableView(this)), model_(new MarketplaceModel(this)), proxy_(new QSortFilterProxyModel(this)),
      refreshButton_(new QPushButton(tr("Refresh"), this)), status_(new QLabel(this)),
      installButton_(new QPushButton(tr("Install / Update"), this)), removeButton_(new QPushButton(tr("Remove"), this)),
      updateAllButton_(new QPushButton(tr("Update All"), this)), sync_(new PluginRepositorySync(this)) {
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Repository:"), this));
    top->addWidget(repository_, 1);
    top->addWidget(refreshButton_);
    filter_->setPlaceholderText(tr("Filter by name, tag or description"));
    proxy_->setSourceModel(model_);
    proxy_->setFilterKeyColumn(-1);
    proxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    list_->setModel(proxy_);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setSelectionBehavior(QAbstractItemView::SelectRows);
    list_->setShowGrid(false);
    list_->verticalHeader()->hide();
    list_->horizontalHeader()->setSectionResizeMode(kDescription, QHeaderView::Stretch);
    status_->setTextFormat(Qt::PlainText);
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
    connect(refreshButton_, &QPushButton::clicked, this, &PluginMarketplaceWidget::refresh);
    connect(filter_, &QLineEdit::textChanged, proxy_, &QSortFilterProxyModel::setFilterFixedString);
    connect(sync_, &PluginRepositorySync::finished, this, &PluginMarketplaceWidget::onSynced);
    connect(installButton_, &QPushButton::clicked, this, [this] { install(selectedEntries()); });
    connect(removeButton_, &QPushButton::clicked, this, &PluginMarketplaceWidget::removeSelected);
    connect(updateAllButton_, &QPushButton::clicked, this, [this] { install(model_->updates()); });
    setBusy(false);
}

QString PluginMarketplaceWidget::repository() {
    return openSettings()->value(QLatin1StringView(kRepositoryKey), QLatin1StringView(kDefaultRepository)).toString();
}

QString PluginMarketplaceWidget::cacheDirectory() const {
    return QFileInfo(openSettings()->fileName()).absolutePath() + u'/' + QLatin1StringView(kCacheFolder);
}

void PluginMarketplaceWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!loaded_) {
        loaded_ = true;
        refresh();
    }
}

void PluginMarketplaceWidget::setBusy(bool busy) {
    refreshButton_->setEnabled(!busy);
    repository_->setEnabled(!busy);
    const bool available = !busy && model_->rowCount() > 0;
    installButton_->setEnabled(available);
    removeButton_->setEnabled(available);
    updateAllButton_->setEnabled(available);
}

void PluginMarketplaceWidget::refresh() {
    if (sync_->isRunning()) {
        return;
    }
    const QString url = repository_->text().trimmed();
    if (!validPluginRepository(url)) {
        status_->setText(tr("Use a repository URL without credentials, or a local path."));
        return;
    }
    openSettings()->setValue(QLatin1StringView(kRepositoryKey), url);
    setBusy(true);
    status_->setText(tr("Fetching %1 with git…").arg(url));
    sync_->sync(gitExecutable(), url, cacheDirectory());
}

void PluginMarketplaceWidget::onSynced(bool ok, const QString& message) {
    model_->setEntries(sync_->entries());
    setBusy(false);
    if (!ok) {
        status_->setText(tr("Could not fetch the plugin repository. Check the URL and that your Git credential manager "
                            "can reach it (private repositories need access).\n%1")
                             .arg(message.left(kStatusLimit)));
        return;
    }
    status_->setText(tr("%n plugin(s) available.", nullptr, model_->rowCount()));
}

QList<MarketplaceEntry> PluginMarketplaceWidget::selectedEntries() const {
    QList<MarketplaceEntry> result;
    const auto selected = list_->selectionModel()->selectedRows();
    for (const auto& row : selected) {
        const auto source = proxy_->mapToSource(row);
        if (source.isValid()) {
            result.append(model_->entry(source.row()));
        }
    }
    return result;
}

void PluginMarketplaceWidget::install(const QList<MarketplaceEntry>& entries) {
    if (entries.isEmpty()) {
        status_->setText(tr("Nothing to install or update."));
        return;
    }
    setBusy(true);
    status_->setText(tr("Updating plugins…"));
    const MarketplaceChange change{MarketplaceChange::Action::Install, cacheDirectory(), entries};
    runPluginChange(this, change, [this](const PluginReport& report) {
        setBusy(false);
        const QString installed = report.changed.join(QStringLiteral(", ")).left(kStatusLimit);
        const QString failed = report.failures.join(u'\n').left(kStatusLimit);
        if (report.cancelled) {
            status_->setText(tr("Cancelled. %n plugin(s) updated.", nullptr, static_cast<int>(report.changed.size())));
        } else {
            status_->setText(failed.isEmpty() ? tr("Installed: %1").arg(installed)
                                               : tr("Installed: %1\nFailed: %2").arg(installed, failed));
        }
    });
}

void PluginMarketplaceWidget::removeSelected() {
    const auto entries = selectedEntries();
    if (entries.isEmpty()
        || QMessageBox::question(this, tr("Remove Plugins"), tr("Remove %n plugin(s)?", nullptr, static_cast<int>(entries.size())))
               != QMessageBox::Yes) {
        return;
    }
    setBusy(true);
    status_->setText(tr("Removing plugins…"));
    const MarketplaceChange change{MarketplaceChange::Action::Remove, cacheDirectory(), entries};
    runPluginChange(this, change, [this](const PluginReport& report) {
        setBusy(false);
        if (report.cancelled) {
            status_->setText(tr("Cancelled. %n plugin(s) removed.", nullptr, static_cast<int>(report.changed.size())));
        } else {
            status_->setText(report.failures.isEmpty() ? tr("Removed.") : report.failures.join(u'\n').left(kStatusLimit));
        }
    });
}

}  // namespace je
