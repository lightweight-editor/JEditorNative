#include "ui/SettingsDialog.h"
#include "ui/UiMetrics.h"

#include "core/JsonTranslator.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/EditingTools.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFutureWatcher>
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
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kListWidth = 200;
constexpr double kScreenShare = 0.6;
constexpr int kMaxTabLimit = 100;
constexpr int kMaxIdleSeconds = 3600;
constexpr int kNameColumn = 0;
constexpr int kShortcutColumn = 1;
constexpr int kActionRole = Qt::UserRole + 1;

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
    splitter->addWidget(createNavigation());
    auto* content = new QWidget(this);
    auto* pages = new QVBoxLayout(content);
    auto* title = new QLabel(content);
    title->setTextFormat(Qt::PlainText);
    QFont heading = font();
    heading.setPixelSize(scaled(18));
    heading.setBold(true);
    title->setFont(heading);
    pages->addWidget(title);
    pages->addWidget(stack_, 1);
    connect(list_, &QListWidget::currentTextChanged, title, &QLabel::setText);
    splitter->addWidget(content);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({scaled(kListWidth), width() - scaled(kListWidth)});
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        applyAll();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &SettingsDialog::applyAll);
    connect(list_, &QListWidget::currentRowChanged, stack_, &QStackedWidget::setCurrentIndex);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(buttons);
}

QWidget* SettingsDialog::createNavigation() {
    auto* navigation = new QWidget(this);
    auto* layout = new QVBoxLayout(navigation);
    auto* filter = new QLineEdit(navigation);
    filter->setPlaceholderText(tr("Find") + QStringLiteral("   Ctrl+F"));
    filter->setClearButtonEnabled(true);
    filter->setMinimumHeight(scaled(32));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setSpacing(scaled(3));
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
    connect(filter, &QLineEdit::textChanged, this, [this](const QString& query) {
        const QString text = query.trimmed();
        QListWidgetItem* first = nullptr;
        for (int row = 0; row < list_->count(); ++row) {
            QListWidgetItem* item = list_->item(row);
            item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
            if (!first && !item->isHidden()) {
                first = item;
            }
        }
        if (first && (!list_->currentItem() || list_->currentItem()->isHidden())) {
            list_->setCurrentItem(first);
        }
    });
    return navigation;
}

void SettingsDialog::addPage(SettingsPage* page) {
    page->setParent(stack_);
    pages_.append(page);
    list_->addItem(page->title());
    stack_->addWidget(page);
    if (list_->currentRow() < 0) {
        list_->setCurrentRow(0);
    }
}

void SettingsDialog::showPage(const QString& title) {
    for (int row = 0; row < list_->count(); ++row) {
        if (list_->item(row)->text() == title) {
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
      autoSaveIdle_(new QSpinBox(this)) {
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
}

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
    if (language != initialLanguage_) {
        initialLanguage_ = language;
        QMessageBox::information(this, title(), tr("The interface language changes the next time JEditor Native starts."));
    }
}

RunSettingsPage::RunSettingsPage(QWidget* parent)
    : SettingsPage(parent),
      showPlots_(new QCheckBox(tr("Show matplotlib plots in the Plots tool window"), this)),
      shell_(new QComboBox(this)) {
    const std::unique_ptr<QSettings> settings = openSettings();
    showPlots_->setChecked(settings->value(QLatin1StringView(kShowPlotsKey), true).toBool());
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
    item->setText(kShortcutColumn, shortcutText(shortcuts));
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
