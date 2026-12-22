#include "ui/AppearancePage.h"

#include "core/Settings.h"
#include "ui/MainMenuBar.h"
#include "ui/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>

namespace je {

namespace {

constexpr int kMinimumFontSize = 6;
constexpr int kMaximumFontSize = 48;
constexpr int kDefaultUiFontSize = 11;
// 介面縮放的選項：值為設定檔裡的寫法 / The UI scale choices; values are what the settings file holds.
const char* const kScaleValues[] = {"auto", "1", "1.25", "1.5", "1.75", "2"};
const char* const kScaleLabels[] = {"Automatic (per-monitor DPI)", "100%", "125%", "150%", "175%", "200%"};

void selectData(QComboBox* combo, const QString& value) {
    const int index = combo->findData(value);
    combo->setCurrentIndex(index >= 0 ? index : 0);
}

}  // namespace

AppearancePage::AppearancePage(QWidget* parent)
    : SettingsPage(parent),
      theme_(new QComboBox(this)),
      scheme_(new QComboBox(this)),
      style_(new QComboBox(this)),
      scale_(new QComboBox(this)),
      uiFamily_(new QFontComboBox(this)),
      uiSize_(new QSpinBox(this)),
      uiDefault_(new QCheckBox(tr("System default"), this)),
      editorFamily_(new QFontComboBox(this)),
      editorSize_(new QSpinBox(this)),
      editorDefault_(new QCheckBox(tr("Default"), this)),
      menuRow_(new QCheckBox(tr("Show the main menu in a separate row"), this)) {
    fillChoices();
    buildLayout();
    loadFonts();
    connect(&ThemeManager::instance(), &ThemeManager::catalogChanged, this, [this] {
        fillThemes();
        fillSchemes();
    });
}

void AppearancePage::fillChoices() {
    ThemeManager& manager = ThemeManager::instance();
    fillThemes();
    fillSchemes();
    for (const WidgetStyleInfo& style : manager.widgetStyles()) {
        style_->addItem(style.name, style.id);
    }
    selectData(style_, manager.widgetStyleId());
    for (std::size_t i = 0; i < std::size(kScaleValues); ++i) {
        scale_->addItem(tr(kScaleLabels[i]), QLatin1StringView(kScaleValues[i]));
    }
    selectData(scale_, openSettings()->value(settings_keys::kUiScale, QStringLiteral("auto")).toString());
    editorFamily_->setFontFilters(QFontComboBox::MonospacedFonts);
}

void AppearancePage::buildLayout() {
    auto* importButton = new QPushButton(tr("Import…"), this);
    connect(importButton, &QPushButton::clicked, this, &AppearancePage::importScheme);
    auto* schemeRow = new QWidget(this);
    auto* schemeLayout = new QHBoxLayout(schemeRow);
    schemeLayout->setContentsMargins(0, 0, 0, 0);
    schemeLayout->addWidget(scheme_, 1);
    schemeLayout->addWidget(importButton);

    auto* form = new QFormLayout(this);
    form->addRow(tr("Theme:"), theme_);
    form->addRow(tr("Editor color scheme:"), schemeRow);
    form->addRow(tr("Widget style:"), style_);
    menuRow_->setChecked(MainMenuBar::usesSeparateRow());
    form->addRow(QString(), menuRow_);
    form->addRow(tr("UI font:"), createFontRow(uiFamily_, uiSize_, uiDefault_));
    form->addRow(tr("Editor font:"), createFontRow(editorFamily_, editorSize_, editorDefault_));
    form->addRow(tr("UI scale:"), scale_);
    auto* note = new QLabel(tr("The UI scale takes effect the next time JEditor Native starts."), this);
    note->setWordWrap(true);
    form->addRow(QString(), note);
}

void AppearancePage::loadFonts() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString uiFamily = settings->value(settings_keys::kUiFontFamily).toString();
    uiDefault_->setChecked(uiFamily.isEmpty());
    uiFamily_->setCurrentFont(uiFamily.isEmpty() ? font() : QFont(uiFamily));
    const int uiSize = settings->value(settings_keys::kUiFontSize, 0).toInt();
    uiSize_->setValue(uiSize > 0 ? uiSize : std::max(kDefaultUiFontSize, font().pointSize()));
    const QFont editor = ThemeManager::instance().baseEditorFont();
    editorDefault_->setChecked(settings->value(settings_keys::kEditorFontFamily).toString().isEmpty());
    editorFamily_->setCurrentFont(editor);
    editorSize_->setValue(editor.pointSize());
}

QWidget* AppearancePage::createFontRow(QFontComboBox* family, QSpinBox* size, QCheckBox* useDefault) {
    auto* row = new QWidget(this);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    size->setRange(kMinimumFontSize, kMaximumFontSize);
    size->setSuffix(tr(" pt"));
    layout->addWidget(family, 1);
    layout->addWidget(size);
    layout->addWidget(useDefault);
    connect(useDefault, &QCheckBox::toggled, family, [family](bool checked) { family->setEnabled(!checked); });
    return row;
}

QString AppearancePage::title() const {
    return tr("Appearance");
}

void AppearancePage::fillThemes() {
    const auto& manager = ThemeManager::instance();
    const auto current = theme_->count() > 0 ? theme_->currentData().toString() : manager.uiThemeId();
    theme_->clear();
    for (const auto& theme : manager.uiThemes()) {
        theme_->addItem(theme.name, theme.id);
    }
    selectData(theme_, current);
}

void AppearancePage::fillSchemes() {
    const QString current = scheme_->count() > 0 ? scheme_->currentData().toString() : ThemeManager::instance().colorSchemeId();
    scheme_->clear();
    scheme_->addItem(tr("Match Theme"), QString());
    for (const ColorScheme& scheme : ThemeManager::instance().colorSchemes()) {
        scheme_->addItem(scheme.source.isEmpty() ? scheme.name : tr("%1 (imported)").arg(scheme.name), scheme.id);
    }
    selectData(scheme_, current);
}

void AppearancePage::importScheme() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Color Scheme"), QString(), tr("Color schemes (*.icls *.json)"));
    if (path.isEmpty()) {
        return;
    }
    ThemeManager::instance().importColorScheme(path, this, [this](const QString& id, const QString& error) {
        if (id.isEmpty()) {
            QMessageBox::warning(this, tr("Import Color Scheme"), tr("Could not import: %1").arg(error));
            return;
        }
        selectData(scheme_, id);
    });
}

void AppearancePage::apply() {
    ThemeManager& manager = ThemeManager::instance();
    if (theme_->currentData().toString() != manager.uiThemeId()) {
        manager.setUiTheme(theme_->currentData().toString());
    }
    if (scheme_->currentData().toString() != manager.colorSchemeId()) {
        manager.setColorScheme(scheme_->currentData().toString());
    }
    if (style_->currentData().toString() != manager.widgetStyleId()) {
        manager.setWidgetStyle(style_->currentData().toString());
    }
    manager.setUiFont(uiDefault_->isChecked() ? QString() : uiFamily_->currentFont().family(), uiDefault_->isChecked() ? 0 : uiSize_->value());
    manager.setEditorFont(editorDefault_->isChecked() ? QString() : editorFamily_->currentFont().family(), editorSize_->value());
    openSettings()->setValue(settings_keys::kUiScale, scale_->currentData().toString());
    if (menuRow_->isChecked() != MainMenuBar::usesSeparateRow()) {
        MainMenuBar::setSeparateRow(menuRow_->isChecked());
    }
}

}  // namespace je
