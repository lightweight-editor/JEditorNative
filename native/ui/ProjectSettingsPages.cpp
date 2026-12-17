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
    const std::unique_ptr<QSettings> settings = openSettings();
    auto* box = new QGroupBox(tr("Appearance"), this);
    rightMargin_ = new QSpinBox(box);
    rightMargin_->setRange(0, kMaxMargin);
    rightMargin_->setValue(settings->value(key(settings_keys::kEditorRightMargin), settings_defaults::kRightMargin).toInt());
    visualGuides_ = new QLineEdit(settings->value(key(settings_keys::kEditorVisualGuides), key(settings_defaults::kVisualGuides)).toString(), box);
    visualGuides_->setPlaceholderText(tr("For example: 80, 100"));
    const auto check = [&settings, box](const QString& text, const char* name, bool fallback) {
        auto* checkBox = new QCheckBox(text, box);
        checkBox->setChecked(settings->value(key(name), fallback).toBool());
        return checkBox;
    };
    showWhitespace_ = check(tr("Show whitespaces"), settings_keys::kEditorShowWhitespace, settings_defaults::kShowWhitespace);
    indentGuides_ = check(tr("Show indent guides"), settings_keys::kEditorIndentGuides, settings_defaults::kIndentGuides);
    breadcrumbs_ = check(tr("Show breadcrumbs"), settings_keys::kEditorBreadcrumbs, settings_defaults::kBreadcrumbs);
    stickyLines_ = check(tr("Show sticky lines while scrolling"), settings_keys::kEditorStickyLines, settings_defaults::kStickyLines);
    inlayHints_ = check(tr("Show inlay hints"), settings_keys::kEditorInlayHints, settings_defaults::kInlayHints);
    softWrapFiles_ = new QLineEdit(settings->value(key(settings_keys::kEditorSoftWrapFiles), key(settings_defaults::kSoftWrapFiles)).toString(), box);
    auto* form = new QFormLayout(box);
    form->addRow(tr("Hard wrap at (right margin):"), rightMargin_);
    form->addRow(tr("Visual guides:"), visualGuides_);
    for (QCheckBox* checkBox : {showWhitespace_, indentGuides_, breadcrumbs_, stickyLines_, inlayHints_}) {
        form->addRow(QString(), checkBox);
    }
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
    auto* form = new QFormLayout(box);
    form->addRow(tr("Strip trailing spaces on save:"), stripTrailing_);
    form->addRow(QString(), finalNewline_);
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
    layout->addWidget(new QLabel(tr("Spaces per indent level; new tabs use it (Python: 4, JSON and YAML: 2, as in PyCharm)."), box));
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
    return tr("Editor");
}

void EditorSettingsPage::apply() {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(key(settings_keys::kEditorRightMargin), rightMargin_->value());
    settings->setValue(key(settings_keys::kEditorVisualGuides), visualGuides_->text().trimmed());
    settings->setValue(key(settings_keys::kEditorShowWhitespace), showWhitespace_->isChecked());
    settings->setValue(key(settings_keys::kEditorIndentGuides), indentGuides_->isChecked());
    settings->setValue(key(settings_keys::kEditorBreadcrumbs), breadcrumbs_->isChecked());
    settings->setValue(key(settings_keys::kEditorStickyLines), stickyLines_->isChecked());
    settings->setValue(key(settings_keys::kEditorInlayHints), inlayHints_->isChecked());
    settings->setValue(key(settings_keys::kEditorSoftWrapFiles), softWrapFiles_->text().trimmed());
    settings->setValue(key(settings_keys::kEditorStripTrailingSpaces), stripTrailing_->currentData());
    settings->setValue(key(settings_keys::kEditorEnsureFinalNewline), finalNewline_->isChecked());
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
