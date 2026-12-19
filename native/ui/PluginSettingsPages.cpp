#include "ui/PluginSettingsPages.h"

#include "core/BackgroundTasks.h"
#include "core/Interpreter.h"
#include "core/LanguageRegistry.h"
#include "core/LanguageServers.h"
#include "core/PluginExecution.h"
#include "ui/LspManager.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/PluginJobs.h"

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
#include <QSignalBlocker>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMenu>
#include <QThreadPool>
#include <QtConcurrentRun>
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

// 一個語言可選的排版程式：自動、語言伺服器、內建的 Python 排版程式與提供這個語言的外掛排版程式
// The formatters a language can choose: automatic, the language server, the built-in Python formatters (ruff,
// black, autopep8, yapf) and the plugin formatters that handle the language.
QComboBox* formatterChoice(const QString& languageId, const QString& current) {
    auto* box = new QComboBox;
    box->addItem(PluginsSettingsPage::tr("Automatic"), QString());
    box->addItem(PluginsSettingsPage::tr("Language server"), QStringLiteral("server"));
    if (languageId == QStringLiteral("python")) {
        for (const QString& tool : pythonFormatterTools()) {
            box->addItem(tool == QLatin1String("ruff") ? QStringLiteral("ruff format") : tool, tool);
        }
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
    auto* folderButton = new QPushButton(tr("Open Plugins Folder"), page);
    auto* install = new QPushButton(tr("Install Plugin from Folder…"), page);
    auto* textMate = new QPushButton(QStringLiteral("TextMate"), page);
    auto* menu = new QMenu(textMate);
    menu->setObjectName(QStringLiteral("textMateMenu"));
    menu->addAction(tr("Import TextMate Grammar…"), this, [this] {
        installSource(QFileDialog::getOpenFileName(this, tr("Import TextMate Grammar"), {},
                      tr("TextMate grammars (*.tmLanguage.json *.tmLanguage *.plist)")), true);
    });
    menu->addAction(tr("Import TextMate Bundle…"), this, [this] {
        installSource(QFileDialog::getExistingDirectory(this, tr("Import TextMate Bundle")), true);
    });
    textMate->setMenu(menu);
    remove_ = new QPushButton(tr("Remove"), page);
    remove_->setObjectName(QStringLiteral("removeInstalledPlugin"));
    connect(remove_, &QPushButton::clicked, this, &PluginsSettingsPage::removeInstalled);
    settingsBox_ = new QGroupBox(tr("Plugin settings"), page);
    settingsForm_ = new QFormLayout(settingsBox_);
    settingsBox_->hide();
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(folderButton);
    buttons->addWidget(install);
    buttons->addWidget(textMate);
    buttons->addWidget(remove_);
    buttons->addStretch(1);
    auto* layout = new QVBoxLayout(page);
    auto* intro = new QLabel(tr("Plugins add programming languages, commands, formatters, file templates, translations, "
                                "colour schemes and themes. Changes apply to tabs opened afterwards."),
                             page);
    // 長說明要換行，否則它的寬度會撐大整個設定視窗 / The long text wraps, or it would widen the whole window.
    intro->setWordWrap(true);
    layout->addWidget(intro);
    layout->addWidget(list_, 1);
    layout->addWidget(settingsBox_);
    layout->addLayout(buttons);
    connect(folderButton, &QPushButton::clicked, this, &PluginsSettingsPage::openFolder);
    connect(install, &QPushButton::clicked, this, &PluginsSettingsPage::installFromFolder);
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int) {
        pendingEnabled_.insert(item->data(kPluginName, kIdRole).toString(), item->checkState(kPluginName) == Qt::Checked);
    });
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
    remove_->setEnabled(plugin && !plugin->builtIn && QDir(plugin->directory).dirName() == id);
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
    const QSignalBlocker blocker(list_);
    list_->clear();
    showPluginSettings();
    for (const PluginInfo& plugin : PluginRegistry::instance().plugins()) {
        auto* item = new QTreeWidgetItem(list_);
        item->setText(kPluginName, plugin.name);
        item->setText(kPluginVersion, plugin.version);
        item->setText(kPluginSource, plugin.builtIn ? tr("Built-in") : QDir::toNativeSeparators(plugin.directory));
        item->setText(kPluginDescription, plugin.description);
        item->setData(kPluginName, kIdRole, plugin.id);
        const bool enabled = pendingEnabled_.value(plugin.id, plugin.enabled);
        item->setCheckState(kPluginName, enabled ? Qt::Checked : Qt::Unchecked);
    }
    for (int column = 0; column < kPluginDescription; ++column) {
        list_->resizeColumnToContents(column);
    }
}

void PluginsSettingsPage::apply() {
    if (pendingEnabled_.isEmpty() && pendingSettings_.isEmpty()) {
        return;
    }
    PluginPreferences preferences{std::move(pendingEnabled_), std::move(pendingSettings_)};
    pendingEnabled_.clear();
    pendingSettings_.clear();
    runPluginChange(this, std::move(preferences), [this](const PluginReport& report) {
        if (report.cancelled) {
            populate();
        }
    });
}

void PluginsSettingsPage::installFromFolder() {
    installSource(QFileDialog::getExistingDirectory(this, tr("Install Plugin from Folder")), false);
}

void PluginsSettingsPage::installSource(const QString& source, bool textMate) {
    if (source.isEmpty()) {
        return;
    }
    const auto inspect = textMate ? inspectTextMate : inspectPluginFolder;
    inspect(this, source, [this, source, textMate](const std::optional<PluginInstallPlan>& plan, const QString& error) {
        if (!plan) {
            const auto message = textMate ? tr("Could not import TextMate grammars from %1. %2")
                                          : tr("%1 has no valid plugin.json. %2");
            QMessageBox::warning(this, tr("Install Plugin"), message.arg(QDir::toNativeSeparators(source), error));
            return;
        }
        if (!plan->installedDigest.isEmpty()
            && QMessageBox::question(this, tr("Install Plugin"), tr("Replace the installed plugin %1?").arg(plan->name))
                   != QMessageBox::Yes) {
            return;
        }
        runPluginChange(this, *plan, [this](const PluginReport& report) {
            if (!report.failures.isEmpty()) {
                QMessageBox::warning(this, tr("Install Plugin"), report.failures.first());
            }
        });
    });
}

void PluginsSettingsPage::removeInstalled() {
    const auto* item = list_->currentItem();
    if (!item || !remove_->isEnabled()) {
        return;
    }
    const auto id = item->data(kPluginName, kIdRole).toString();
    const auto name = item->text(kPluginName);
    if (QMessageBox::question(this, tr("Remove Plugins"), tr("Remove %1?").arg(name)) != QMessageBox::Yes) {
        return;
    }
    const MarketplaceEntry entry{id, name, {}, {}, {}, {}};
    MarketplaceChange change{MarketplaceChange::Action::Remove, {}, {entry}};
    runPluginChange(this, std::move(change), [this, id](const PluginReport& report) {
        if (!report.failures.isEmpty()) {
            QMessageBox::warning(this, tr("Remove Plugins"), report.failures.first());
        } else if (!report.changed.isEmpty()) {
            pendingEnabled_.remove(id);
            pendingSettings_.remove(id);
        }
    });
}

void PluginsSettingsPage::openFolder() {
    auto* watcher = new QFutureWatcher<QString>(this);
    const auto token = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::instance().watch(watcher, tr("Open Plugins Folder"), [token] { token->store(true); });
    connect(watcher, &QObject::destroyed, [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        const auto path = watcher->future().takeResult();
        if (!token->load() && (path.isEmpty() || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))) {
            QMessageBox::warning(this, tr("Plugins"), tr("Could not open the plugins folder."));
        }
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [token] {
        const auto folder = PluginRegistry::userPluginDirectory();
        return !token->load() && !pluginLink(QFileInfo(folder)) && QDir().mkpath(folder) ? folder : QString();
    }));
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
        } else if (QFileInfo(candidates.value(0).value(0)).fileName() == executableName(QStringLiteral("JEditorDocs"))) {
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
