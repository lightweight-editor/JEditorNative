#include "ui/SettingsDialog.h"
#include "ui/UiMetrics.h"

#include "core/InlineDebugValues.h"
#include "core/JsonTranslator.h"
#include "core/KeymapShortcuts.h"
#include "core/LanguageRegistry.h"
#include "core/PluginRegistry.h"
#include "core/PriceUpdates.h"
#include "core/Settings.h"
#include "ui/EditingTools.h"
#ifdef Q_OS_WIN
#include "ui/ExplorerExtension.h"
#include "ui/ExplorerMenu.h"
#include "ui/FileAssociations.h"
#include "ui/OpenWithDefault.h"
#include <QApplication>
#include <QDesktopServices>
#include <QOperatingSystemVersion>
#include <QPointer>
#endif
#include "ui/Icons.h"
#include "ui/UpdateChecker.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kListWidth = 220;
constexpr int kNavigationMinimum = 170;
constexpr int kPagePadding = 22;
constexpr int kNavigationPadding = 10;
constexpr int kButtonsPadding = 12;
constexpr double kHeadingScale = 1.3;
// 讀一行設定不需要更寬；清單與表格的頁面不受限 / A line of settings needs no more width; pages with lists or tables are not limited.
constexpr int kFormWidth = 720;
// 清單項目的資料：頁面在 stack 裡的索引（分類標題是 -1）與頁名、分類
// List item data: the page's stack index (-1 for a category heading), its title and its category.
constexpr int kPageIndexRole = Qt::UserRole + 10;
constexpr int kPageTitleRole = Qt::UserRole + 11;
constexpr int kCategoryRole = Qt::UserRole + 12;
// 分類底下的頁面縮排幾個空白 / How many spaces pages under a category are indented by.
constexpr int kPageIndent = 4;
constexpr double kScreenShare = 0.6;
constexpr int kMaxTabLimit = 100;
constexpr int kMaxIdleSeconds = 3600;
constexpr int kNameColumn = 0;
constexpr int kShortcutColumn = 1;
constexpr int kActionRole = Qt::UserRole + 1;

// 表單頁：下拉選單與數字欄保持自己的寬度，只有文字欄會變寬；整頁不超過好讀的寬度
// A form page: combo boxes and number fields keep their own width and only text fields grow, and the page stays within a
// readable width.
void tidyForm(QWidget* page) {
    const auto forms = page->findChildren<QFormLayout*>();
    for (QFormLayout* form : forms) {
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        form->setVerticalSpacing(scaled(kNavigationPadding));
        form->setHorizontalSpacing(scaled(kPagePadding) / 2);
    }
    // 下拉選單的清單也是子元件，但在自己的彈出視窗裡，不算 / A combo box's list is a child too, but lives in its own popup window.
    const auto views = page->findChildren<QAbstractItemView*>();
    const bool hasList = std::any_of(views.cbegin(), views.cend(), [page](const QAbstractItemView* view) { return page->isAncestorOf(view); });
    if (qobject_cast<QFormLayout*>(page->layout()) != nullptr && !hasList) {
        page->layout()->setContentsMargins(0, 0, 0, 0);
        page->setMaximumWidth(scaled(kFormWidth));
    }
}

QString shortcutText(const QList<QKeySequence>& shortcuts) {
    QStringList parts;
    for (const QKeySequence& shortcut : shortcuts) {
        parts.append(shortcut.toString(QKeySequence::NativeText));
    }
    return parts.join(QStringLiteral(", "));
}

}  // namespace

SettingsDialog::SettingsDialog(QWidget* parent)
    : QDialog(parent), list_(new QListWidget(this)), stack_(new QStackedWidget(this)) {
    setWindowTitle(tr("Settings"));
    if (parent != nullptr) {
        resize((parent->window()->size() * kScreenShare).expandedTo({scaled(kListWidth) * 4, scaled(kListWidth) * 3}));
    }
    auto* splitter = new QSplitter(this);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(1);
    splitter->addWidget(createNavigation());
    splitter->addWidget(createContent());
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({scaled(kListWidth), width() - scaled(kListWidth)});
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    const int padding = scaled(kButtonsPadding);
    buttons->setContentsMargins(padding, padding, padding, padding);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        applyAll();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &SettingsDialog::applyAll);
    connect(list_, &QListWidget::currentRowChanged, this, &SettingsDialog::showRow);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(splitter, 1);
    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    layout->addWidget(line);
    layout->addWidget(buttons);
}

QWidget* SettingsDialog::createContent() {
    auto* content = new QWidget(this);
    auto* pages = new QVBoxLayout(content);
    const int padding = scaled(kPagePadding);
    pages->setContentsMargins(padding, padding, padding, padding / 2);
    pages->setSpacing(padding / 2);
    auto* title = new QLabel(content);
    title->setTextFormat(Qt::PlainText);
    QFont heading = font();
    heading.setPixelSize(qRound(uiUnit() * kHeadingScale));
    heading.setBold(true);
    title->setFont(heading);
    // 分類放在標題上方，搜尋跳到某一頁時看得出它在哪裡 / The category sits above the title, so a page reached by searching still
    // shows where it belongs.
    auto* category = new QLabel(content);
    category->setTextFormat(Qt::PlainText);
    category->setForegroundRole(QPalette::PlaceholderText);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(0);
    titles->addWidget(category);
    titles->addWidget(title);
    pages->addLayout(titles);
    pages->addWidget(stack_, 1);
    connect(list_, &QListWidget::currentRowChanged, title, [this, title, category](int row) {
        const QListWidgetItem* item = list_->item(row);
        title->setText(item != nullptr ? item->data(kPageTitleRole).toString() : QString());
        category->setText(item != nullptr ? item->data(kCategoryRole).toString() : QString());
        category->setVisible(!category->text().isEmpty());
    });
    return content;
}

QWidget* SettingsDialog::createNavigation() {
    auto* navigation = new QWidget(this);
    // 和主視窗的面板同色，一眼就和右邊的內容分開 / In the colour of the main window's panels, so it stands apart from the content.
    navigation->setAutoFillBackground(true);
    navigation->setBackgroundRole(QPalette::Base);
    navigation->setMinimumWidth(scaled(kNavigationMinimum));
    auto* layout = new QVBoxLayout(navigation);
    const int padding = scaled(kNavigationPadding);
    layout->setContentsMargins(padding, padding, padding, padding);
    layout->setSpacing(padding);
    auto* filter = new QLineEdit(navigation);
    filter->setPlaceholderText(tr("Find") + QStringLiteral("   Ctrl+F"));
    filter->setClearButtonEnabled(true);
    filter->addAction(icon(IconId::Search, IconTone::Muted), QLineEdit::LeadingPosition);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(filter);
    layout->addWidget(list_, 1);
    auto* shortcut = new QShortcut(QKeySequence::Find, navigation);
    connect(shortcut, &QShortcut::activated, filter, [filter] {
        filter->setFocus();
        filter->selectAll();
    });
    for (Qt::Key key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Down}) {
        auto* select = new QShortcut(QKeySequence(key), filter);
        select->setContext(Qt::WidgetShortcut);
        connect(select, &QShortcut::activated, this, [this] { list_->setFocus(); });
    }
    connect(filter, &QLineEdit::textChanged, this, &SettingsDialog::filterPages);
    return navigation;
}

void SettingsDialog::showRow(int row) {
    const QListWidgetItem* item = list_->item(row);
    const int index = item != nullptr ? item->data(kPageIndexRole).toInt() : -1;
    if (index >= 0) {
        stack_->setCurrentIndex(index);
    }
}

// 頁面裡看得到的選項文字：標籤、按鈕、群組、下拉選項與分頁標籤；搜尋時比對它們，像 PyCharm 搜尋設定內容
// The option texts a page shows: labels, buttons, group boxes, combo items and tab titles; searching matches them,
// as PyCharm's settings search does.
QString SettingsDialog::pageText(const QWidget* page) {
    QStringList parts;
    for (const QLabel* label : page->findChildren<QLabel*>()) {
        parts.append(label->text());
    }
    for (const QAbstractButton* button : page->findChildren<QAbstractButton*>()) {
        parts.append(button->text());
    }
    for (const QGroupBox* box : page->findChildren<QGroupBox*>()) {
        parts.append(box->title());
    }
    for (const QComboBox* combo : page->findChildren<QComboBox*>()) {
        for (int i = 0; i < combo->count(); ++i) {
            parts.append(combo->itemText(i));
        }
    }
    for (const QTabWidget* tabs : page->findChildren<QTabWidget*>()) {
        for (int i = 0; i < tabs->count(); ++i) {
            parts.append(tabs->tabText(i));
        }
    }
    return parts.join(u'\n').remove(u'&');
}

void SettingsDialog::filterPages(const QString& query) {
    const QString text = query.trimmed();
    QListWidgetItem* first = nullptr;
    QListWidgetItem* heading = nullptr;
    bool headingUsed = false;
    const auto closeHeading = [&heading, &headingUsed] {
        if (heading != nullptr) {
            heading->setHidden(!headingUsed);
        }
    };
    for (int row = 0; row < list_->count(); ++row) {
        QListWidgetItem* item = list_->item(row);
        const int index = item->data(kPageIndexRole).toInt();
        if (index < 0) {
            closeHeading();
            heading = item;
            headingUsed = false;
            continue;
        }
        const bool matches = text.isEmpty() || item->data(kPageTitleRole).toString().contains(text, Qt::CaseInsensitive)
                             || item->data(kCategoryRole).toString().contains(text, Qt::CaseInsensitive)
                             || pageText(stack_->widget(index)).contains(text, Qt::CaseInsensitive);
        item->setHidden(!matches);
        if (item->data(kCategoryRole).toString().isEmpty()) {
            closeHeading();
            heading = nullptr;
        } else if (matches) {
            headingUsed = true;
        }
        if (first == nullptr && matches) {
            first = item;
        }
    }
    closeHeading();
    if (first != nullptr && (list_->currentItem() == nullptr || list_->currentItem()->isHidden())) {
        list_->setCurrentItem(first);
    }
}

void SettingsDialog::addPage(SettingsPage* page, const QString& category) {
    page->setParent(stack_);
    pages_.append(page);
    tidyForm(page);
    if (!category.isEmpty() && category != lastCategory_) {
        // 分類標題不能選，只用來分組 / A category heading cannot be selected; it only groups the pages below.
        auto* heading = new QListWidgetItem(category, list_);
        heading->setFlags(Qt::NoItemFlags);
        QFont bold = list_->font();
        bold.setBold(true);
        heading->setFont(bold);
        heading->setData(kPageIndexRole, -1);
        heading->setData(kPageTitleRole, category);
    }
    lastCategory_ = category;
    const QString indent = category.isEmpty() ? QString() : QString(kPageIndent, u' ');
    auto* item = new QListWidgetItem(indent + page->title(), list_);
    item->setData(kPageIndexRole, stack_->addWidget(page));
    item->setData(kPageTitleRole, page->title());
    item->setData(kCategoryRole, category);
    if (list_->currentRow() < 0) {
        list_->setCurrentItem(item);
    }
}

void SettingsDialog::showPage(const QString& title) {
    for (int row = 0; row < list_->count(); ++row) {
        const QListWidgetItem* item = list_->item(row);
        if (item->data(kPageIndexRole).toInt() >= 0 && item->data(kPageTitleRole).toString() == title) {
            list_->setCurrentRow(row);
        }
    }
}

void SettingsDialog::applyAll() {
    for (SettingsPage* page : std::as_const(pages_)) {
        page->apply();
    }
    emit applied();
}

GeneralSettingsPage::GeneralSettingsPage(QWidget* parent)
    : SettingsPage(parent),
      language_(new QComboBox(this)),
      openMode_(new QComboBox(this)),
      tabLimit_(new QSpinBox(this)),
      indentOnPaste_(new QCheckBox(tr("Indent pasted lines to the caret"), this)),
      autoSaveOnDeactivate_(new QCheckBox(tr("Save files when switching to a different application"), this)),
      autoSaveIdle_(new QSpinBox(this)),
      checkUpdates_(new QCheckBox(tr("Check GitHub for a new version once a day"), this)),
      updatePrices_(new QCheckBox(tr("Update API prices from models.dev once a day"), this)) {
    const std::unique_ptr<QSettings> settings = openSettings();
    language_->addItem(tr("Same as the system"), QString());
    for (const InterfaceLanguage& language : builtInLanguages()) {
        language_->addItem(language.name, language.locale);
    }
    // 外掛也能加介面語言 / Plugins can add interface languages too.
    for (const PluginContribution& translation : PluginRegistry::instance().translations()) {
        if (language_->findData(translation.locale) < 0) {
            language_->addItem(translation.name, translation.locale);
        }
    }
    initialLanguage_ = settings->value(QLatin1StringView(kInterfaceLanguageKey)).toString();
    language_->setCurrentIndex(std::max(0, language_->findData(initialLanguage_)));
    openMode_->addItem(tr("Ask"), QLatin1StringView(kOpenModeAsk));
    openMode_->addItem(tr("New window"), QLatin1StringView(kOpenModeNewWindow));
    openMode_->addItem(tr("This window"), QLatin1StringView(kOpenModeThisWindow));
    openMode_->setCurrentIndex(std::max(0, openMode_->findData(settings->value(settings_keys::kOpenProjectMode,
                                                                                QLatin1StringView(kOpenModeAsk)))));
    tabLimit_->setRange(0, kMaxTabLimit);
    tabLimit_->setSpecialValueText(tr("Unlimited"));
    tabLimit_->setValue(settings->value(QLatin1StringView(kTabLimitKey), kDefaultTabLimit).toInt());
    indentOnPaste_->setChecked(settings->value(QLatin1StringView(kIndentOnPasteKey), true).toBool());
    auto* layout = new QFormLayout(this);
    layout->addRow(tr("Interface language:"), language_);
    layout->addRow(tr("Open a project in:"), openMode_);
    layout->addRow(tr("Editor tab limit:"), tabLimit_);
    layout->addRow(QString(), indentOnPaste_);
    // 和 PyCharm 一樣：切到別的程式時存檔（預設開），閒置自動存檔（預設關）
    // As in PyCharm: save when switching to another application (on by default), save when idle (off).
    autoSaveOnDeactivate_->setChecked(
        settings->value(QLatin1StringView(EditingTools::kAutoSaveOnDeactivateKey), true).toBool());
    autoSaveIdle_->setRange(0, kMaxIdleSeconds);
    autoSaveIdle_->setSpecialValueText(tr("Off"));
    autoSaveIdle_->setSuffix(tr(" s"));
    autoSaveIdle_->setValue(settings->value(QLatin1StringView(EditingTools::kAutoSaveIdleSecondsKey), 0).toInt());
    layout->addRow(QString(), autoSaveOnDeactivate_);
    layout->addRow(tr("Save files when idle for:"), autoSaveIdle_);
    checkUpdates_->setChecked(settings->value(QLatin1StringView(UpdateChecker::kEnabledKey), true).toBool());
    layout->addRow(QString(), checkUpdates_);
    updatePrices_->setObjectName(QStringLiteral("updateApiPrices"));
    updatePrices_->setChecked(priceUpdatesEnabled());
    layout->addRow(QString(), updatePrices_);
#ifdef Q_OS_WIN
    const ExplorerMenu menu(QCoreApplication::applicationFilePath());
    if (menu.isAvailable()) {
        explorerMenu_ = new QCheckBox(tr("Show “Open with JEditor Native” in File Explorer"), this);
        explorerMenu_->setObjectName(QStringLiteral("explorerMenu"));
        initialExplorerMenu_ = menu.isEnabled();
        explorerMenu_->setChecked(initialExplorerMenu_);
        layout->addRow(QString(), explorerMenu_);
        if (QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11) {
            auto* note = new QLabel(tr("If needed, Windows 11 will ask for administrator approval to install the unsigned menu extension. This may affect other accounts."), this);
            note->setWordWrap(true);
            note->hide();
            connect(explorerMenu_, &QCheckBox::toggled, note, &QLabel::setVisible);
            layout->addRow(QString(), note);
        }
        addOpenWith(layout);
    }
#endif
}

#ifdef Q_OS_WIN
void GeneralSettingsPage::addOpenWith(QFormLayout* layout) {
    initialOpenWith_ = FileAssociations(QCoreApplication::applicationFilePath()).isEnabled();
    openWith_ = new QCheckBox(tr("Show JEditor Native in “Open with” and Default apps"), this);
    openWith_->setObjectName(QStringLiteral("openWith"));
    openWith_->setChecked(initialOpenWith_);
    layout->addRow(QString(), openWith_);
    // Windows 只讓使用者自己選預設程式，所以這裡只帶使用者過去
    // Windows lets only the user pick a default app, so this just takes them there.
    defaultApps_ = new QPushButton(tr("Choose Default Apps…"), this);
    defaultApps_->setObjectName(QStringLiteral("defaultApps"));
    defaultApps_->setToolTip(tr("Opens Windows Settings. Apply the option above first."));
    defaultApps_->setEnabled(initialOpenWith_);
    connect(defaultApps_, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(FileAssociations::defaultAppsPage()); });
    auto* row = new QHBoxLayout;
    row->addWidget(defaultApps_);
    row->addStretch();
    layout->addRow(QString(), row);
}

void GeneralSettingsPage::applyOpenWith() {
    if (!openWith_) {
        return;
    }
    const FileAssociations associations(QCoreApplication::applicationFilePath());
    const bool wanted = openWith_->isChecked();
    // 裝了新的語言外掛後，已登記的清單也要跟上 / The registered list follows language plugins installed since.
    const QStringList extensions = openableExtensions(LanguageRegistry::instance().languages());
    if (wanted == initialOpenWith_ && (!wanted || associations.extensions() == extensions)) {
        return;
    }
    const bool success = wanted ? associations.enable(extensions, FileAssociations::description())
                                : associations.disable();
    // 記住選擇，關掉之後下次啟動才不會又加回去 / The choice is kept, so that turning it off lasts beyond the next start.
    open_with::setWanted(wanted);
    initialOpenWith_ = associations.isEnabled();
    openWith_->setChecked(initialOpenWith_);
    defaultApps_->setEnabled(initialOpenWith_);
    if (!success) {
        QMessageBox::warning(this, title(), tr("Could not update the file types in Windows."));
    }
}

static void installExplorerExtension() {
    using Result = ExplorerExtension::Result;
    static QPointer<QFutureWatcher<Result>> pending;
    if (pending || QOperatingSystemVersion::current() < QOperatingSystemVersion::Windows11) {
        return;
    }
    const QString executable = QCoreApplication::applicationFilePath();
    auto* watcher = new QFutureWatcher<Result>(qApp);
    pending = watcher;
    QObject::connect(watcher, &QFutureWatcherBase::finished, watcher, [watcher, executable] {
        pending = nullptr;
        watcher->deleteLater();
        const auto result = watcher->result();
        if (result == Result::Installed || result == Result::AlreadyInstalled || !ExplorerMenu(executable).isEnabled()) {
            return;
        }
        const auto message = result == Result::Cancelled
            ? QObject::tr("Installation cancelled. You can still use the command under “Show more options”.")
            : QObject::tr("The Windows 11 extension could not be installed. Use “Show more options” or retry with Explorer\\Install.cmd.");
        auto* notice = new QMessageBox(QMessageBox::Information, QObject::tr("Open with JEditor Native"),
                                       message, QMessageBox::Ok, QApplication::activeWindow());
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->open();
    });
    watcher->setFuture(QtConcurrent::run([executable] {
        return ExplorerExtension::ensureInstalled(executable);
    }));
}
#endif

QString GeneralSettingsPage::title() const {
    return tr("General");
}

void GeneralSettingsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString language = language_->currentData().toString();
    settings->setValue(QLatin1StringView(kInterfaceLanguageKey), language);
    settings->setValue(settings_keys::kOpenProjectMode, openMode_->currentData().toString());
    settings->setValue(QLatin1StringView(kTabLimitKey), tabLimit_->value());
    settings->setValue(QLatin1StringView(kIndentOnPasteKey), indentOnPaste_->isChecked());
    settings->setValue(QLatin1StringView(EditingTools::kAutoSaveOnDeactivateKey), autoSaveOnDeactivate_->isChecked());
    settings->setValue(QLatin1StringView(EditingTools::kAutoSaveIdleSecondsKey), autoSaveIdle_->value());
    settings->setValue(QLatin1StringView(UpdateChecker::kEnabledKey), checkUpdates_->isChecked());
    settings->setValue(QLatin1StringView(kUpdatePricesKey), updatePrices_->isChecked());
#ifdef Q_OS_WIN
    if (explorerMenu_ && explorerMenu_->isChecked() != initialExplorerMenu_) {
        const ExplorerMenu menu(QCoreApplication::applicationFilePath());
        const bool success = menu.setEnabled(explorerMenu_->isChecked(), tr("Open with JEditor Native"));
        initialExplorerMenu_ = menu.isEnabled();
        explorerMenu_->setChecked(initialExplorerMenu_);
        if (!success) {
            QMessageBox::warning(this, title(), tr("Could not update the File Explorer menu."));
        } else if (initialExplorerMenu_) {
            installExplorerExtension();
        }
    }
    applyOpenWith();
#endif
    if (language != initialLanguage_) {
        initialLanguage_ = language;
        QMessageBox::information(this, title(), tr("The interface language changes the next time JEditor Native starts."));
    }
}

RunSettingsPage::RunSettingsPage(QWidget* parent)
    : SettingsPage(parent),
      showPlots_(new QCheckBox(tr("Show matplotlib plots in the Plots tool window"), this)),
      showValuesInline_(new QCheckBox(tr("Show debugger values inline"), this)),
      justMyCode_(new QCheckBox(tr("Debug only my own code, not libraries"), this)),
      childProcesses_(new QCheckBox(tr("Also debug the child processes that a Python program starts"), this)),
      shell_(new QComboBox(this)) {
    const std::unique_ptr<QSettings> settings = openSettings();
    showPlots_->setChecked(settings->value(QLatin1StringView(kShowPlotsKey), true).toBool());
    showValuesInline_->setChecked(settings->value(inline_debug::kShowValuesInlineKey, true).toBool());
    justMyCode_->setChecked(settings->value(settings_keys::kDebugJustMyCode, true).toBool());
    childProcesses_->setChecked(settings->value(settings_keys::kDebugChildProcesses, true).toBool());
    shell_->setEditable(true);
    shell_->setInsertPolicy(QComboBox::NoInsert);
    shell_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    shell_->setEditText(settings->value(settings_keys::kTerminalShell).toString());
#ifdef Q_OS_WIN
    shell_->lineEdit()->setPlaceholderText(tr("pwsh.exe -NoLogo (or powershell.exe when pwsh is missing)"));
#else
    shell_->lineEdit()->setPlaceholderText(tr("$SHELL (or /bin/bash when it is not set)"));
#endif
    // 偵測要讀磁碟，在工作執行緒做；目前目錄就是專案，裡面的同名程式不列出
    // Detection reads the disk, so it runs on a worker; the current directory is the project, whose
    // same-named programs are never listed.
    auto* watcher = new QFutureWatcher<QList<ShellChoice>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        addDetectedShells(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(&detectShells, QProcessEnvironment::systemEnvironment(), QDir::currentPath()));
    auto* layout = new QFormLayout(this);
    layout->addRow(QString(), showPlots_);
    layout->addRow(QString(), showValuesInline_);
    layout->addRow(QString(), justMyCode_);
    layout->addRow(QString(), childProcesses_);
    layout->addRow(tr("Terminal shell:"), shell_);
    auto* note = new QLabel(tr("The shell starts from an argument list, never through another shell. New terminal tabs use it."), this);
    note->setWordWrap(true);
    layout->addRow(QString(), note);
}

void RunSettingsPage::addDetectedShells(const QList<ShellChoice>& shells) {
    // 加入第一個項目時 QComboBox 會換掉編輯框的文字：先記下使用者的文字與游標再放回去
    // Adding the first item replaces the edit text, so the user's text and caret are put back afterwards.
    const QString text = shell_->currentText();
    const int caret = shell_->lineEdit()->cursorPosition();
    const QSignalBlocker blocker(shell_);
    for (const ShellChoice& shell : shells) {
        const QString line = shellCommandLine(shell.command);
        shell_->addItem(line);
        shell_->setItemData(shell_->count() - 1, shell.name, Qt::ToolTipRole);
    }
    shell_->setEditText(text);
    shell_->lineEdit()->setCursorPosition(caret);
}

QString RunSettingsPage::title() const {
    return tr("Run and Terminal");
}

void RunSettingsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(QLatin1StringView(kShowPlotsKey), showPlots_->isChecked());
    settings->setValue(inline_debug::kShowValuesInlineKey, showValuesInline_->isChecked());
    settings->setValue(settings_keys::kDebugJustMyCode, justMyCode_->isChecked());
    settings->setValue(settings_keys::kDebugChildProcesses, childProcesses_->isChecked());
    settings->setValue(settings_keys::kTerminalShell, shell_->currentText().trimmed());
}

KeymapSettingsPage::KeymapSettingsPage(const QList<QAction*>& actions, QWidget* parent)
    : SettingsPage(parent), actions_(actions), filter_(new QLineEdit(this)), tree_(new QTreeWidget(this)),
      editor_(new QKeySequenceEdit(this)) {
    filter_->setPlaceholderText(tr("Search actions or shortcuts"));
    tree_->setHeaderLabels({tr("Action"), tr("Shortcut")});
    tree_->setRootIsDecorated(false);
    tree_->header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
    for (QAction* action : std::as_const(actions_)) {
        auto* item = new QTreeWidgetItem(tree_, {action->text().section(u'\t', 0, 0).remove(u'&'), shortcutText(action->shortcuts())});
        item->setData(kNameColumn, kActionRole, QVariant::fromValue(static_cast<QObject*>(action)));
    }
    auto* reset = new QPushButton(tr("Reset to Default"), this);
    auto* remove = new QPushButton(tr("Remove Shortcut"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Shortcut:"), this));
    row->addWidget(editor_, 1);
    row->addWidget(remove);
    row->addWidget(reset);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(filter_);
    layout->addWidget(tree_, 1);
    layout->addLayout(row);
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& text) {
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = tree_->topLevelItem(i);
            item->setHidden(!item->text(kNameColumn).contains(text, Qt::CaseInsensitive)
                            && !item->text(kShortcutColumn).contains(text, Qt::CaseInsensitive));
        }
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this] { onSelected(); });
    connect(editor_, &QKeySequenceEdit::editingFinished, this, [this] { setShortcut(editor_->keySequence(), false); });
    connect(remove, &QPushButton::clicked, this, [this] { setShortcut(QKeySequence(), false); });
    connect(reset, &QPushButton::clicked, this, [this] { setShortcut(QKeySequence(), true); });
}

QString KeymapSettingsPage::title() const {
    return tr("Keymap");
}

void KeymapSettingsPage::onSelected() {
    const QSignalBlocker blocker(editor_);
    QTreeWidgetItem* item = tree_->currentItem();
    editor_->setKeySequence(item != nullptr ? QKeySequence::fromString(item->text(kShortcutColumn).section(u',', 0, 0),
                                                                       QKeySequence::NativeText)
                                            : QKeySequence());
}

void KeymapSettingsPage::setShortcut(const QKeySequence& shortcut, bool reset) {
    QTreeWidgetItem* item = tree_->currentItem();
    if (item == nullptr) {
        return;
    }
    auto* action = qobject_cast<QAction*>(item->data(kNameColumn, kActionRole).value<QObject*>());
    const QList<QKeySequence> shortcuts =
        reset ? action->property(kDefaultShortcutsProperty).value<QList<QKeySequence>>()
              : (shortcut.isEmpty() ? QList<QKeySequence>() : QList<QKeySequence>{shortcut});
    // 兩個動作用同一組鍵時 Qt 一個都不執行，所以先問要不要從其他動作拿掉
    // Qt runs neither of two actions that share keys, so ask first whether to take them from the others.
    if (!reset && !shortcut.isEmpty() && !resolveConflicts(item, shortcut.toString(QKeySequence::NativeText))) {
        onSelected();
        return;
    }
    item->setText(kShortcutColumn, shortcutText(shortcuts));
}

bool KeymapSettingsPage::resolveConflicts(QTreeWidgetItem* item, const QString& shortcut) {
    QStringList rows;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        rows.append(tree_->topLevelItem(i)->text(kShortcutColumn));
    }
    const QList<int> conflicts = keymap::conflictingRows(rows, tree_->indexOfTopLevelItem(item), shortcut);
    if (conflicts.isEmpty()) {
        return true;
    }
    QStringList names;
    for (const int row : conflicts) {
        names.append(tree_->topLevelItem(row)->text(kNameColumn));
    }
    const ConflictChoice choice = conflictPrompt_ ? conflictPrompt_(shortcut, names) : askConflict(shortcut, names);
    if (choice == ConflictChoice::Remove) {
        for (const int row : conflicts) {
            QTreeWidgetItem* other = tree_->topLevelItem(row);
            other->setText(kShortcutColumn, keymap::withoutShortcut(other->text(kShortcutColumn), shortcut));
        }
    }
    return choice != ConflictChoice::Cancel;
}

KeymapSettingsPage::ConflictChoice KeymapSettingsPage::askConflict(const QString& shortcut, const QStringList& actions) {
    QMessageBox box(QMessageBox::Warning, tr("Keymap"),
                    tr("%1 is already assigned to: %2. Remove it from the other actions?").arg(shortcut, actions.join(tr(", "))),
                    QMessageBox::NoButton, this);
    QAbstractButton* remove = box.addButton(tr("Remove"), QMessageBox::AcceptRole);
    QAbstractButton* leave = box.addButton(tr("Leave"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(static_cast<QPushButton*>(remove));
    box.exec();
    if (box.clickedButton() == remove) {
        return ConflictChoice::Remove;
    }
    return box.clickedButton() == leave ? ConflictChoice::Leave : ConflictChoice::Cancel;
}

void KeymapSettingsPage::apply() {
    // 和預設不同的才寫進設定，預設以後改了也跟得上
    // Only shortcuts that differ from the default are written, so later default changes still apply.
    const std::unique_ptr<QSettings> settings = openSettings();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = tree_->topLevelItem(i);
        auto* action = qobject_cast<QAction*>(item->data(kNameColumn, kActionRole).value<QObject*>());
        const QString key = QLatin1StringView(settings_keys::kKeymapPrefix) + actionKeymapName(action);
        const QString defaults = shortcutText(action->property(kDefaultShortcutsProperty).value<QList<QKeySequence>>());
        const QString chosen = item->text(kShortcutColumn);
        if (chosen == defaults) {
            settings->remove(key);
            continue;
        }
        QStringList portable;
        for (const QString& part : chosen.split(QStringLiteral(", "), Qt::SkipEmptyParts)) {
            portable.append(QKeySequence::fromString(part, QKeySequence::NativeText).toString(QKeySequence::PortableText));
        }
        settings->setValue(key, portable.join(QStringLiteral("; ")));
    }
}

}  // namespace je
