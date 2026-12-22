#include "ui/ProjectSettingsPages.h"

#include "core/LanguageRegistry.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kMaxMargin = 1000;
constexpr int kMaxIndent = 16;
constexpr int kLanguageColumn = 0;
constexpr int kIndentColumn = 1;
constexpr int kLanguageIdRole = Qt::UserRole + 1;

QString key(const char* name) {
    return QLatin1StringView(name);
}

void selectData(QComboBox* combo, const QString& value) {
    combo->setCurrentIndex(std::max(0, combo->findData(value)));
}

}  // namespace

PythonToolsPage::PythonToolsPage(QWidget* parent)
    : SettingsPage(parent), testRunner_(new QComboBox(this)), docstringFormat_(new QComboBox(this)) {
    testRunner_->addItem(tr("Autodetect (pytest if installed, else unittest)"), QStringLiteral("autodetect"));
    testRunner_->addItem(QStringLiteral("pytest"), QStringLiteral("pytest"));
    testRunner_->addItem(QStringLiteral("unittest"), QStringLiteral("unittest"));
    docstringFormat_->addItem(QStringLiteral("reStructuredText"), QStringLiteral("rest"));
    docstringFormat_->addItem(QStringLiteral("Google"), QStringLiteral("google"));
    docstringFormat_->addItem(QStringLiteral("NumPy"), QStringLiteral("numpy"));
    docstringFormat_->addItem(tr("Plain"), QStringLiteral("plain"));
    const std::unique_ptr<QSettings> settings = openSettings();
    selectData(testRunner_, settings->value(key(settings_keys::kDefaultTestRunner), key(settings_defaults::kTestRunner)).toString());
    selectData(docstringFormat_,
               settings->value(key(settings_keys::kDocstringFormat), key(settings_defaults::kDocstringFormat)).toString());
    auto* layout = new QFormLayout(this);
    layout->addRow(tr("Default test runner:"), testRunner_);
    layout->addRow(tr("Docstring format:"), docstringFormat_);
}

QString PythonToolsPage::title() const {
    return tr("Python Integrated Tools");
}

void PythonToolsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(key(settings_keys::kDefaultTestRunner), testRunner_->currentData());
    settings->setValue(key(settings_keys::kDocstringFormat), docstringFormat_->currentData());
}

EditorSettingsPage::EditorSettingsPage(QWidget* parent) : SettingsPage(parent) {
    auto* content = new QWidget(this);
    auto* column = new QVBoxLayout(content);
    column->addWidget(createAppearanceBox());
    column->addWidget(createSaveBox());
    column->addWidget(createIndentBox());
    column->addWidget(createTemplateBox());
    column->addStretch(1);
    // 內容比對話框高時可以捲動 / Scrollable when the content is taller than the dialog.
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll);
}

QWidget* EditorSettingsPage::createAppearanceBox() {
    // 邊界、參考線、空白、麵包屑等畫面選項在「編輯器」頁（即時套用）；這裡只留換行的檔案類型
    // The margin, guides, whitespace, breadcrumbs and other display options are on the Editor page,
    // which applies them live; only the soft-wrap file types stay here.
    const std::unique_ptr<QSettings> settings = openSettings();
    auto* box = new QGroupBox(tr("Soft Wraps"), this);
    softWrapFiles_ = new QLineEdit(settings->value(key(settings_keys::kEditorSoftWrapFiles), key(settings_defaults::kSoftWrapFiles)).toString(), box);
    auto* form = new QFormLayout(box);
    form->addRow(tr("Soft-wrap these files:"), softWrapFiles_);
    return box;
}

QWidget* EditorSettingsPage::createSaveBox() {
    const std::unique_ptr<QSettings> settings = openSettings();
    auto* box = new QGroupBox(tr("On Save"), this);
    stripTrailing_ = new QComboBox(box);
    stripTrailing_->addItem(tr("None"), trailingSpacesName(TrailingSpaces::None));
    stripTrailing_->addItem(tr("Modified lines"), trailingSpacesName(TrailingSpaces::Modified));
    stripTrailing_->addItem(tr("All"), trailingSpacesName(TrailingSpaces::All));
    selectData(stripTrailing_,
               settings->value(key(settings_keys::kEditorStripTrailingSpaces), key(settings_defaults::kStripTrailingSpaces)).toString());
    finalNewline_ = new QCheckBox(tr("Ensure every saved file ends with a line break"), box);
    finalNewline_->setChecked(
        settings->value(key(settings_keys::kEditorEnsureFinalNewline), settings_defaults::kEnsureFinalNewline).toBool());
    reformatOnSave_ = new QCheckBox(tr("Reformat code when saving with Ctrl+S or Save All"), box);
    reformatOnSave_->setToolTip(tr("Uses the formatter chosen for each language under Languages. Plugin formatters are not run on save."));
    reformatOnSave_->setChecked(
        settings->value(key(settings_keys::kEditorReformatOnSave), settings_defaults::kReformatOnSave).toBool());
    auto* form = new QFormLayout(box);
    form->addRow(tr("Strip trailing spaces on save:"), stripTrailing_);
    form->addRow(QString(), finalNewline_);
    form->addRow(QString(), reformatOnSave_);
    return box;
}

QWidget* EditorSettingsPage::createIndentBox() {
    auto* box = new QGroupBox(tr("Tabs and Indents"), this);
    indents_ = new QTableWidget(0, 2, box);
    indents_->setHorizontalHeaderLabels({tr("Language"), tr("Indent")});
    indents_->horizontalHeader()->setSectionResizeMode(kLanguageColumn, QHeaderView::Stretch);
    indents_->verticalHeader()->hide();
    for (const LanguageDefinition& language : LanguageRegistry::instance().languages()) {
        const int row = indents_->rowCount();
        indents_->insertRow(row);
        auto* name = new QTableWidgetItem(language.name);
        name->setFlags(name->flags() & ~Qt::ItemIsEditable);
        name->setData(kLanguageIdRole, language.id);
        indents_->setItem(row, kLanguageColumn, name);
        auto* size = new QSpinBox(indents_);
        size->setRange(1, kMaxIndent);
        size->setValue(indentSize(language.id));
        indents_->setCellWidget(row, kIndentColumn, size);
    }
    auto* layout = new QVBoxLayout(box);
    auto* help = new QLabel(tr("Spaces per indent level; new tabs use it (Python: 4, JSON and YAML: 2, as in PyCharm)."), box);
    // 窄的設定視窗裡要換行，不撐寬頁面 / Wraps in a narrow settings window instead of widening the page.
    help->setWordWrap(true);
    layout->addWidget(help);
    layout->addWidget(indents_);
    return box;
}

QWidget* EditorSettingsPage::createTemplateBox() {
    auto* box = new QGroupBox(tr("File Templates: Python File"), this);
    pythonTemplate_ = new QPlainTextEdit(openSettings()->value(key(settings_keys::kPythonFileTemplate)).toString(), box);
    pythonTemplate_->setPlaceholderText(tr("Empty by default. Variables: ${NAME} ${PROJECT_NAME} ${USER} ${DATE} ${TIME} ${YEAR}"));
    auto* layout = new QVBoxLayout(box);
    layout->addWidget(pythonTemplate_);
    return box;
}

QString EditorSettingsPage::title() const {
    return tr("Code Style and Templates");
}

void EditorSettingsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(key(settings_keys::kEditorSoftWrapFiles), softWrapFiles_->text().trimmed());
    settings->setValue(key(settings_keys::kEditorStripTrailingSpaces), stripTrailing_->currentData());
    settings->setValue(key(settings_keys::kEditorEnsureFinalNewline), finalNewline_->isChecked());
    settings->setValue(key(settings_keys::kEditorReformatOnSave), reformatOnSave_->isChecked());
    settings->setValue(key(settings_keys::kPythonFileTemplate), pythonTemplate_->toPlainText());
    for (int row = 0; row < indents_->rowCount(); ++row) {
        const QString language = indents_->item(row, kLanguageColumn)->data(kLanguageIdRole).toString();
        const int value = static_cast<QSpinBox*>(indents_->cellWidget(row, kIndentColumn))->value();
        const QString indentKey = key(settings_keys::kEditorIndentPrefix) + language;
        // 和預設一樣就不寫，日後預設改了也跟得上 / Equal to the default: not written, so later defaults still apply.
        if (value == defaultIndentSize(language)) {
            settings->remove(indentKey);
        } else {
            settings->setValue(indentKey, value);
        }
    }
}

VersionControlPage::VersionControlPage(QWidget* parent)
    : SettingsPage(parent), gitPath_(new QLineEdit(this)), updateMethod_(new QComboBox(this)), messageMargin_(new QSpinBox(this)) {
    const std::unique_ptr<QSettings> settings = openSettings();
    gitPath_->setText(settings->value(key(settings_keys::kGitExecutable)).toString());
    gitPath_->setPlaceholderText(tr("git on PATH"));
    auto* browse = new QToolButton(this);
    browse->setText(QStringLiteral("…"));
    connect(browse, &QToolButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Path to Git executable"), gitPath_->text());
        if (!path.isEmpty()) {
            gitPath_->setText(path);
        }
    });
    updateMethod_->addItem(tr("Fast-forward only"), QStringLiteral("ff-only"));
    updateMethod_->addItem(tr("Rebase"), QStringLiteral("rebase"));
    updateMethod_->addItem(tr("Merge"), QStringLiteral("merge"));
    selectData(updateMethod_, settings->value(key(settings_keys::kGitUpdateMethod), key(settings_defaults::kUpdateMethod)).toString());
    messageMargin_->setRange(0, kMaxMargin);
    messageMargin_->setValue(settings->value(key(settings_keys::kCommitMessageMargin), settings_defaults::kCommitMessageMargin).toInt());
    auto* row = new QHBoxLayout;
    row->addWidget(gitPath_, 1);
    row->addWidget(browse);
    auto* layout = new QFormLayout(this);
    layout->addRow(tr("Path to Git executable:"), row);
    layout->addRow(tr("Update Project method:"), updateMethod_);
    layout->addRow(tr("Commit message right margin:"), messageMargin_);
}

QString VersionControlPage::title() const {
    return tr("Version Control");
}

void VersionControlPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(key(settings_keys::kGitExecutable), gitPath_->text().trimmed());
    settings->setValue(key(settings_keys::kGitUpdateMethod), updateMethod_->currentData());
    settings->setValue(key(settings_keys::kCommitMessageMargin), messageMargin_->value());
}

}  // namespace je
