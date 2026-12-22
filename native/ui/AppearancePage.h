#pragma once

#include "ui/SettingsPage.h"

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QSpinBox;

namespace je {

/// 設定對話框的「外觀」頁：主題、編輯器配色（可匯入 .icls）、元件樣式、介面與編輯器字型、介面縮放。
/// The Settings dialog's Appearance page: theme, editor colour scheme (with .icls import), widget
/// style, UI and editor fonts, and the UI scale.
class AppearancePage : public SettingsPage {
public:
    explicit AppearancePage(QWidget* parent = nullptr);

    QString title() const override;
    void apply() override;

private:
    void fillChoices();
    void buildLayout();
    void loadFonts();
    void fillThemes();
    void fillSchemes();
    void importScheme();
    QWidget* createFontRow(QFontComboBox* family, QSpinBox* size, QCheckBox* useDefault);

    QComboBox* theme_;
    QComboBox* scheme_;
    QComboBox* style_;
    QComboBox* scale_;
    QFontComboBox* uiFamily_;
    QSpinBox* uiSize_;
    QCheckBox* uiDefault_;
    QFontComboBox* editorFamily_;
    QSpinBox* editorSize_;
    QCheckBox* editorDefault_;
    QCheckBox* menuRow_;
};

}  // namespace je
