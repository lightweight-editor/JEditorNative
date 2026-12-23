#pragma once

#include "core/EditorViewOptions.h"
#include "ui/SettingsPage.h"

class QCheckBox;
class QFormLayout;
class QLineEdit;
class QSpinBox;

namespace je {

class EditorDecorations;

/// Settings › Editor：右邊界、參考線、空白字元、行號、縮排參考線、方法分隔線、導覽列、固定行、
/// 嵌入提示與執行標記。
/// Settings › Editor: the right margin, guides, whitespace, line numbers, indent guides, method
/// separators, breadcrumbs, sticky lines, inlay hints and run markers.
class EditorViewPage : public SettingsPage {
public:
    explicit EditorViewPage(EditorDecorations* decorations, QWidget* parent = nullptr);

    QString title() const override;
    void apply() override;

private:
    QCheckBox* addCheck(QFormLayout* layout, const QString& text, bool checked);

    EditorDecorations* decorations_;
    QSpinBox* rightMargin_;
    QLineEdit* guides_;
    QSpinBox* stickyLimit_;
    QCheckBox* whitespace_ = nullptr;
    QCheckBox* lineNumbers_ = nullptr;
    QCheckBox* indentGuides_ = nullptr;
    QCheckBox* separators_ = nullptr;
    QCheckBox* breadcrumbs_ = nullptr;
    QCheckBox* sticky_ = nullptr;
    QCheckBox* minimap_ = nullptr;
    QCheckBox* inlay_ = nullptr;
    QCheckBox* inlayTypes_ = nullptr;
    QCheckBox* inlayParameters_ = nullptr;
    QCheckBox* runGutter_ = nullptr;
    QCheckBox* spelling_ = nullptr;
    QCheckBox* injections_ = nullptr;
    QCheckBox* codeVision_ = nullptr;
    QCheckBox* semanticColors_;
    QLineEdit* acceptedWords_ = nullptr;
};

}  // namespace je
