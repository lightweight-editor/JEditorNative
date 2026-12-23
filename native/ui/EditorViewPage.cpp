#include "ui/EditorViewPage.h"

#include "core/EditorGuides.h"
#include "ui/EditorDecorations.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kMaxMargin = 1000;
constexpr int kMaxSticky = 10;

}  // namespace

EditorViewPage::EditorViewPage(EditorDecorations* decorations, QWidget* parent)
    : SettingsPage(parent), decorations_(decorations), rightMargin_(new QSpinBox(this)), guides_(new QLineEdit(this)),
      stickyLimit_(new QSpinBox(this)) {
    const EditorViewOptions& options = decorations_->options();
    auto* tabs = new QTabWidget(this);
    auto* appearance = new QWidget(tabs);
    auto* insight = new QWidget(tabs);
    tabs->addTab(appearance, tr("Appearance"));
    tabs->addTab(insight, tr("Code Insight"));
    auto* root = new QVBoxLayout(this);
    root->addWidget(tabs);
    auto* layout = new QFormLayout(appearance);
    rightMargin_->setRange(0, kMaxMargin);
    rightMargin_->setSpecialValueText(tr("Off"));
    rightMargin_->setValue(options.rightMargin);
    QStringList guides;
    for (const int column : options.visualGuides) {
        guides.append(QString::number(column));
    }
    guides_->setText(guides.join(QStringLiteral(", ")));
    guides_->setPlaceholderText(QStringLiteral("80, 100"));
    stickyLimit_->setRange(1, kMaxSticky);
    stickyLimit_->setValue(options.stickyLineLimit);
    layout->addRow(tr("Hard wrap at (right margin):"), rightMargin_);
    layout->addRow(tr("Visual guides:"), guides_);
    whitespace_ = addCheck(layout, tr("Show whitespaces"), options.showWhitespace);
    lineNumbers_ = addCheck(layout, tr("Show line numbers"), options.showLineNumbers);
    indentGuides_ = addCheck(layout, tr("Show indent guides"), options.indentGuides);
    separators_ = addCheck(layout, tr("Show method separators"), options.methodSeparators);
    breadcrumbs_ = addCheck(layout, tr("Show breadcrumbs"), options.breadcrumbs);
    sticky_ = addCheck(layout, tr("Show sticky lines while scrolling"), options.stickyLines);
    layout->addRow(tr("Maximum sticky lines:"), stickyLimit_);
    minimap_ = addCheck(layout, tr("Show minimap"), options.minimap);
    auto* code = new QFormLayout(insight);
    codeVision_ = addCheck(code, tr("Code Vision: Python Usages"), options.codeVision);
    semanticColors_ = addCheck(code, tr("Colour names by what they are (language server)"), options.semanticColors);
    inlay_ = addCheck(code, tr("Show inlay hints"), options.inlayHints);
    inlayTypes_ = addCheck(code, tr("Inlay hints: types"), options.inlayTypes);
    inlayParameters_ = addCheck(code, tr("Inlay hints: parameter names"), options.inlayParameters);
    runGutter_ = addCheck(layout, tr("Show run markers in the gutter"), options.runGutter);
    injections_ = addCheck(code, tr("Language injection in Python and Markdown"), options.injections);
    spelling_ = addCheck(code, tr("Check common English typos in comments, strings and Markdown"), options.spelling);
    acceptedWords_ = new QLineEdit(options.acceptedWords.join(QStringLiteral(", ")), this);
    acceptedWords_->setPlaceholderText(tr("Separate words with commas"));
    code->addRow(tr("Accepted words:"), acceptedWords_);
}

QCheckBox* EditorViewPage::addCheck(QFormLayout* layout, const QString& text, bool checked) {
    auto* box = new QCheckBox(text, this);
    box->setChecked(checked);
    layout->addRow(box);
    return box;
}

QString EditorViewPage::title() const {
    return tr("Editor");
}

void EditorViewPage::apply() {
    EditorViewOptions options = decorations_->options();
    options.rightMargin = rightMargin_->value();
    options.visualGuides = parseGuideColumns(guides_->text());
    options.showWhitespace = whitespace_->isChecked();
    options.showLineNumbers = lineNumbers_->isChecked();
    options.indentGuides = indentGuides_->isChecked();
    options.methodSeparators = separators_->isChecked();
    options.breadcrumbs = breadcrumbs_->isChecked();
    options.stickyLines = sticky_->isChecked();
    options.stickyLineLimit = stickyLimit_->value();
    options.minimap = minimap_->isChecked();
    options.semanticColors = semanticColors_->isChecked();
    options.inlayHints = inlay_->isChecked();
    options.inlayTypes = inlayTypes_->isChecked();
    options.inlayParameters = inlayParameters_->isChecked();
    options.runGutter = runGutter_->isChecked();
    options.spelling = spelling_->isChecked();
    options.injections = injections_->isChecked();
    options.codeVision = codeVision_->isChecked();
    options.acceptedWords = acceptedWords_->text().toLower().replace(u',', u' ').simplified().split(u' ', Qt::SkipEmptyParts);
    options.acceptedWords.removeDuplicates();
    decorations_->setOptions(options);
}

}  // namespace je
