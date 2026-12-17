#include "ui/PluginSettingsPages.h"

#include "core/LanguageRegistry.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "syntax/RuleHighlighter.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kIdRole = Qt::UserRole + 1;

enum PluginColumn { kPluginName, kPluginVersion, kPluginSource, kPluginDescription, kPluginColumns };
enum LanguageColumn { kLanguageName, kLanguageFiles, kLanguagePlugin, kLanguageServer, kLanguageColumns };

// 把整個資料夾複製過去（外掛通常只有幾個小檔）/ Copy a whole folder; a plugin is usually a few small files.
bool copyFolder(const QString& source, const QString& target) {
    QDirIterator it(source, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    const QDir sourceDir(source);
    while (it.hasNext()) {
        const QString file = it.next();
        const QString destination = QDir(target).filePath(sourceDir.relativeFilePath(file));
        QDir().mkpath(QFileInfo(destination).absolutePath());
        QFile::remove(destination);
        if (!QFile::copy(file, destination)) {
            return false;
        }
    }
    return true;
}

QString serverText(const QList<QStringList>& servers) {
    QStringList parts;
    for (const QStringList& command : servers) {
        parts.append(command.join(u' '));
    }
    return parts.join(QStringLiteral("  |  "));
}

}  // namespace

PluginsSettingsPage::PluginsSettingsPage(QWidget* parent) : SettingsPage(parent), list_(new QTreeWidget(this)) {
    list_->setColumnCount(kPluginColumns);
    list_->setHeaderLabels({tr("Plugin"), tr("Version"), tr("Source"), tr("Description")});
    list_->setRootIsDecorated(false);
    list_->header()->setSectionResizeMode(kPluginDescription, QHeaderView::Stretch);
    auto* openFolder = new QPushButton(tr("Open Plugins Folder"), this);
    auto* install = new QPushButton(tr("Install Plugin from Folder…"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(openFolder);
    buttons->addWidget(install);
    buttons->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Plugins add programming languages, translations, colour schemes and themes. "
                                    "Changes apply to tabs opened afterwards."),
                                 this));
    layout->addWidget(list_, 1);
    layout->addLayout(buttons);
    connect(openFolder, &QPushButton::clicked, this, [] {
        const QString folder = PluginRegistry::userPluginDirectory();
        QDir().mkpath(folder);
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    connect(install, &QPushButton::clicked, this, &PluginsSettingsPage::installFromFolder);
    populate();
}

QString PluginsSettingsPage::title() const {
    return tr("Plugins");
}

void PluginsSettingsPage::populate() {
    list_->clear();
    for (const PluginInfo& plugin : PluginRegistry::instance().plugins()) {
        auto* item = new QTreeWidgetItem(list_);
        item->setText(kPluginName, plugin.name);
        item->setText(kPluginVersion, plugin.version);
        item->setText(kPluginSource, plugin.builtIn ? tr("Built-in") : QDir::toNativeSeparators(plugin.directory));
        item->setText(kPluginDescription, plugin.description);
        item->setData(kPluginName, kIdRole, plugin.id);
        item->setCheckState(kPluginName, plugin.enabled ? Qt::Checked : Qt::Unchecked);
    }
    for (int column = 0; column < kPluginDescription; ++column) {
        list_->resizeColumnToContents(column);
    }
}

void PluginsSettingsPage::apply() {
    QStringList disabled;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* item = list_->topLevelItem(i);
        if (item->checkState(kPluginName) != Qt::Checked) {
            disabled.append(item->data(kPluginName, kIdRole).toString());
        }
    }
    PluginRegistry::setDisabledIds(disabled);
    reloadPlugins();
    populate();
}

void PluginsSettingsPage::reloadPlugins() {
    PluginRegistry::instance().reload();
    LanguageRegistry::instance().rebuild(PluginRegistry::instance().plugins());
    HighlightRules::clearCache();
}

void PluginsSettingsPage::installFromFolder() {
    const QString source = QFileDialog::getExistingDirectory(this, tr("Install Plugin from Folder"));
    if (source.isEmpty()) {
        return;
    }
    QFile manifest(QDir(source).filePath(QStringLiteral("plugin.json")));
    QString error;
    const std::optional<PluginInfo> info = manifest.open(QIODevice::ReadOnly)
                                               ? parsePluginManifest(manifest.readAll(), source, false, &error)
                                               : std::nullopt;
    if (!info) {
        QMessageBox::warning(this, tr("Install Plugin"),
                             tr("%1 has no valid plugin.json. %2").arg(QDir::toNativeSeparators(source), error));
        return;
    }
    const QString target = QDir(PluginRegistry::userPluginDirectory()).filePath(info->id);
    if (QFileInfo::exists(target)
        && QMessageBox::question(this, tr("Install Plugin"), tr("Replace the installed plugin %1?").arg(info->name))
               != QMessageBox::Yes) {
        return;
    }
    if (!copyFolder(source, target)) {
        QMessageBox::warning(this, tr("Install Plugin"), tr("Could not copy the plugin into %1.").arg(target));
        return;
    }
    reloadPlugins();
    populate();
}

LanguagesSettingsPage::LanguagesSettingsPage(QWidget* parent)
    : SettingsPage(parent),
      table_(new QTableWidget(this)),
      ruffLinter_(new QCheckBox(tr("Also run ruff server for Python files (PEP 8, unused names, naming and import checks "
                                   "with quick fixes, like PyCharm's inspections)"),
                                this)) {
    ruffLinter_->setChecked(openSettings()->value(QLatin1StringView(settings_keys::kLinterPrefix) + QStringLiteral("python"))
                                .toString() != QLatin1StringView(settings_keys::kLinterDisabled));
    table_->setColumnCount(kLanguageColumns);
    table_->setHorizontalHeaderLabels({tr("Language"), tr("Files"), tr("Plugin"), tr("Language server command")});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(kLanguageServer, QHeaderView::Stretch);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Leave the server command empty to use the first default that is installed "
                                    "(see the tooltip). Commands are split by quoting rules, never run through a shell."),
                                 this));
    layout->addWidget(table_, 1);
    layout->addWidget(ruffLinter_);
    populate();
}

QString LanguagesSettingsPage::title() const {
    return tr("Languages");
}

void LanguagesSettingsPage::populate() {
    const QList<LanguageDefinition>& languages = LanguageRegistry::instance().languages();
    const std::unique_ptr<QSettings> settings = openSettings();
    table_->setRowCount(static_cast<int>(languages.size()));
    for (int row = 0; row < languages.size(); ++row) {
        const LanguageDefinition& language = languages[row];
        QStringList files;
        for (const QString& extension : language.extensions) {
            files.append(QStringLiteral("*.") + extension);
        }
        files.append(language.filenames);
        const auto readOnly = [](const QString& text) {
            auto* item = new QTableWidgetItem(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            return item;
        };
        table_->setItem(row, kLanguageName, readOnly(language.name));
        table_->item(row, kLanguageName)->setData(kIdRole, language.id);
        table_->setItem(row, kLanguageFiles, readOnly(files.join(QStringLiteral(", "))));
        table_->setItem(row, kLanguagePlugin, readOnly(language.pluginId));
        auto* server = new QTableWidgetItem(settings->value(QLatin1StringView(settings_keys::kServerPrefix) + language.id).toString());
        server->setToolTip(tr("Default: %1").arg(serverText(language.servers)));
        table_->setItem(row, kLanguageServer, server);
    }
    table_->resizeColumnsToContents();
}

void LanguagesSettingsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString linterKey = QLatin1StringView(settings_keys::kLinterPrefix) + QStringLiteral("python");
    if (ruffLinter_->isChecked()) {
        settings->remove(linterKey);
    } else {
        settings->setValue(linterKey, QLatin1StringView(settings_keys::kLinterDisabled));
    }
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QString key = QLatin1StringView(settings_keys::kServerPrefix)
                            + table_->item(row, kLanguageName)->data(kIdRole).toString();
        const QString command = table_->item(row, kLanguageServer)->text().trimmed();
        if (command.isEmpty()) {
            settings->remove(key);
        } else {
            settings->setValue(key, command);
        }
    }
}

}  // namespace je
