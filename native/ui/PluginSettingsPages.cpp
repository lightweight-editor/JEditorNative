#include "ui/PluginSettingsPages.h"

#include "core/LanguageRegistry.h"
#include "core/LanguageServers.h"
#include "ui/LspManager.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "syntax/RuleHighlighter.h"

#include "ui/PluginCommands.h"
#include "ui/PluginMarketplaceWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QTabWidget>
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
enum LanguageColumn { kLanguageName, kLanguageFiles, kLanguagePlugin, kLanguageServer, kLanguageFormatter, kLanguageColumns };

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

// 一個語言可選的排版程式：自動、語言伺服器、ruff（Python）與提供這個語言的外掛排版程式
// The formatters a language can choose: automatic, the language server, ruff (Python) and the plugin
// formatters that handle the language.
QComboBox* formatterChoice(const QString& languageId, const QString& current) {
    auto* box = new QComboBox;
    box->addItem(PluginsSettingsPage::tr("Automatic"), QString());
    box->addItem(PluginsSettingsPage::tr("Language server"), QStringLiteral("server"));
    if (languageId == QStringLiteral("python")) {
        box->addItem(QStringLiteral("ruff format"), QStringLiteral("ruff"));
    }
    QStringList seen;
    for (const PluginFormatter& formatter : PluginRegistry::instance().formatters()) {
        if (formatter.languages.contains(languageId) && !seen.contains(formatter.pluginId)) {
            seen.append(formatter.pluginId);
            box->addItem(PluginsSettingsPage::tr("Plugin: %1").arg(formatter.pluginId), QStringLiteral("plugin:") + formatter.pluginId);
        }
    }
    box->setCurrentIndex(std::max(0, box->findData(current)));
    return box;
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
    auto* tabs = new QTabWidget(this);
    tabs->addTab(createInstalledTab(), tr("Installed"));
    tabs->addTab(new PluginMarketplaceWidget(tabs), tr("Marketplace"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs);
    // 市集裝好或移除外掛後，已安裝清單跟著更新 / The installed list follows marketplace installs and removals.
    connect(&PluginEvents::instance(), &PluginEvents::pluginsChanged, this, &PluginsSettingsPage::populate);
    populate();
}

QWidget* PluginsSettingsPage::createInstalledTab() {
    auto* page = new QWidget(this);
    list_->setParent(page);
    list_->setColumnCount(kPluginColumns);
    list_->setHeaderLabels({tr("Plugin"), tr("Version"), tr("Source"), tr("Description")});
    list_->setRootIsDecorated(false);
    list_->header()->setSectionResizeMode(kPluginDescription, QHeaderView::Stretch);
    auto* openFolder = new QPushButton(tr("Open Plugins Folder"), page);
    auto* install = new QPushButton(tr("Install Plugin from Folder…"), page);
    settingsBox_ = new QGroupBox(tr("Plugin settings"), page);
    settingsForm_ = new QFormLayout(settingsBox_);
    settingsBox_->hide();
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(openFolder);
    buttons->addWidget(install);
    buttons->addStretch(1);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(new QLabel(tr("Plugins add programming languages, commands, formatters, file templates, translations, "
                                    "colour schemes and themes. Changes apply to tabs opened afterwards."),
                                 page));
    layout->addWidget(list_, 1);
    layout->addWidget(settingsBox_);
    layout->addLayout(buttons);
    connect(openFolder, &QPushButton::clicked, this, [] {
        const QString folder = PluginRegistry::userPluginDirectory();
        QDir().mkpath(folder);
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    connect(install, &QPushButton::clicked, this, &PluginsSettingsPage::installFromFolder);
    connect(list_, &QTreeWidget::currentItemChanged, this, &PluginsSettingsPage::showPluginSettings);
    return page;
}

void PluginsSettingsPage::showPluginSettings() {
    while (settingsForm_->rowCount() > 0) {
        settingsForm_->removeRow(0);
    }
    const QTreeWidgetItem* item = list_->currentItem();
    const QString id = item != nullptr ? item->data(kPluginName, kIdRole).toString() : QString();
    const PluginInfo* plugin = nullptr;
    for (const PluginInfo& candidate : PluginRegistry::instance().plugins()) {
        if (candidate.id == id) {
            plugin = &candidate;
        }
    }
    settingsBox_->setVisible(plugin != nullptr && !plugin->settings.isEmpty());
    if (plugin == nullptr) {
        return;
    }
    // 外掛自己的設定：在指令裡用 ${setting:<鍵>}；密碼之類的不該放這裡
    // The plugin's own settings, used in commands as ${setting:<key>}; secrets do not belong here.
    for (const PluginSetting& setting : plugin->settings) {
        const QString value = pendingSettings_.value(id).value(setting.key, PluginRegistry::settingValue(*plugin, setting.key));
        auto* edit = new QLineEdit(value, settingsBox_);
        edit->setPlaceholderText(setting.defaultValue);
        connect(edit, &QLineEdit::textChanged, this,
                [this, id, key = setting.key](const QString& text) { pendingSettings_[id].insert(key, text); });
        settingsForm_->addRow(setting.title + u':', edit);
    }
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
    bool changed = false;
    QStringList disabled;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* item = list_->topLevelItem(i);
        if (item->checkState(kPluginName) != Qt::Checked) {
            disabled.append(item->data(kPluginName, kIdRole).toString());
        }
        const PluginInfo* plugin = PluginRegistry::instance().plugin(item->data(kPluginName, kIdRole).toString());
        if (plugin && plugin->enabled != (item->checkState(kPluginName) == Qt::Checked)
            && (!plugin->languages.isEmpty() || !plugin->primaryLanguageServers.isEmpty() || !plugin->languageServers.isEmpty())) {
            changed = true;
        }
    }
    PluginRegistry::setDisabledIds(disabled);
    for (auto plugin = pendingSettings_.cbegin(); plugin != pendingSettings_.cend(); ++plugin) {
        for (auto setting = plugin.value().cbegin(); setting != plugin.value().cend(); ++setting) {
            PluginRegistry::setSettingValue(plugin.key(), setting.key(), setting.value());
        }
    }
    pendingSettings_.clear();
    reloadPlugins();
    populate();
    emit PluginEvents::instance().pluginsChanged(changed);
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
    emit PluginEvents::instance().pluginsChanged(!info->languages.isEmpty() || !info->primaryLanguageServers.isEmpty() || !info->languageServers.isEmpty());
}

LanguagesSettingsPage::LanguagesSettingsPage(QWidget* parent)
    : SettingsPage(parent),
      table_(new QTableWidget(this)),
      ruffLinter_(new QCheckBox(tr("Also run ruff server for Python files (PEP 8, unused names, naming and import checks "
                                   "with quick fixes, like PyCharm's inspections)"),
                                this)) {
    const QString linter = openSettings()->value(QLatin1StringView(settings_keys::kLinterPrefix) + QStringLiteral("python")).toString();
    ruffLinter_->setChecked(linter.isEmpty() ? LspManager::bundledPythonServer().isEmpty()
                                              : linter != QLatin1StringView(settings_keys::kLinterDisabled));
    table_->setColumnCount(kLanguageColumns);
    table_->setHorizontalHeaderLabels({tr("Language"), tr("Files"), tr("Plugin"), tr("Language server command"), tr("Formatter")});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(kLanguageServer, QHeaderView::Stretch);
    auto* layout = new QVBoxLayout(this);
    auto* help = new QLabel(tr("Leave commands empty for defaults. Install other language servers from Plugins → Marketplace. "
                               "Restart language servers after changing commands."), this);
    help->setWordWrap(true);
    layout->addWidget(help);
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
        const bool bundled = language.id == QStringLiteral("python") && !LspManager::bundledPythonServer().isEmpty();
        const auto candidates = primaryServerCandidates(language.id, {});
        const QString defaults = bundled ? QStringLiteral("ty server") : serverText(candidates);
        server->setToolTip(tr("Default: %1").arg(defaults.isEmpty() ? tr("Plugins") : defaults));
        if (bundled) {
            table_->item(row, kLanguagePlugin)->setText(tr("Built-in") + QStringLiteral(" · ty"));
        } else if (QFileInfo(candidates.value(0).value(0)).fileName() == QStringLiteral("JEditorDocs.exe")) {
            table_->item(row, kLanguagePlugin)->setText(tr("Built-in") + QStringLiteral(" · JEditorDocs"));
        }
        table_->setItem(row, kLanguageServer, server);
        table_->setCellWidget(row, kLanguageFormatter, formatterChoice(language.id, settings->value(
            QLatin1StringView(PluginsSettingsPage::kFormatterPrefix) + language.id).toString()));
    }
    table_->resizeColumnsToContents();
}

void LanguagesSettingsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString linterKey = QLatin1StringView(settings_keys::kLinterPrefix) + QStringLiteral("python");
    const QString previous = settings->value(linterKey).toString();
    if (!ruffLinter_->isChecked()) {
        settings->setValue(linterKey, QLatin1StringView(settings_keys::kLinterDisabled));
    } else if (previous.isEmpty() || previous == QLatin1StringView(settings_keys::kLinterDisabled)) {
        if (LspManager::bundledPythonServer().isEmpty()) {
            settings->remove(linterKey);
        } else {
            settings->setValue(linterKey, QStringLiteral("ruff server"));
        }
    }
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QString language = table_->item(row, kLanguageName)->data(kIdRole).toString();
        if (const auto* formatter = qobject_cast<QComboBox*>(table_->cellWidget(row, kLanguageFormatter))) {
            const QString formatKey = QLatin1StringView(PluginsSettingsPage::kFormatterPrefix) + language;
            if (formatter->currentData().toString().isEmpty()) {
                settings->remove(formatKey);
            } else {
                settings->setValue(formatKey, formatter->currentData().toString());
            }
        }
        const QString key = QLatin1StringView(settings_keys::kServerPrefix) + language;
        const QString command = table_->item(row, kLanguageServer)->text().trimmed();
        if (command.isEmpty()) {
            settings->remove(key);
        } else {
            settings->setValue(key, command);
        }
    }
}

}  // namespace je
