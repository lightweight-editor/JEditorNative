#pragma once

#include "ui/SettingsPage.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;

namespace je {

/// Settings › Python Integrated Tools：預設測試執行器與 docstring 格式。
/// Settings › Python Integrated Tools: the default test runner and the docstring format.
class PythonToolsPage : public SettingsPage {
public:
    explicit PythonToolsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    QComboBox* testRunner_;
    QComboBox* docstringFormat_;
};

/// Settings › Editor：右邊界與參考線、空白與縮排線、麵包屑、黏住的行、內嵌提示、自動換行的檔案類型、
/// 存檔時的整理、各語言的縮排寬度，以及新 Python 檔的範本。
/// Settings › Editor: right margin and visual guides, whitespace and indent guides, breadcrumbs,
/// sticky lines, inlay hints, soft-wrapped file types, clean-up on save, each language's indent width
/// and the new Python file template.
class EditorSettingsPage : public SettingsPage {
public:
    explicit EditorSettingsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    QWidget* createAppearanceBox();
    QWidget* createSaveBox();
    QWidget* createIndentBox();
    QWidget* createTemplateBox();

    QSpinBox* rightMargin_ = nullptr;
    QLineEdit* visualGuides_ = nullptr;
    QCheckBox* showWhitespace_ = nullptr;
    QCheckBox* indentGuides_ = nullptr;
    QCheckBox* breadcrumbs_ = nullptr;
    QCheckBox* stickyLines_ = nullptr;
    QCheckBox* inlayHints_ = nullptr;
    QLineEdit* softWrapFiles_ = nullptr;
    QComboBox* stripTrailing_ = nullptr;
    QCheckBox* finalNewline_ = nullptr;
    QTableWidget* indents_ = nullptr;
    QPlainTextEdit* pythonTemplate_ = nullptr;
};

/// Settings › Version Control：git 程式、Update Project 的方式、提交訊息的右邊界。
/// Settings › Version Control: the git program, how Update Project merges, the commit message margin.
class VersionControlPage : public SettingsPage {
public:
    explicit VersionControlPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    QLineEdit* gitPath_;
    QComboBox* updateMethod_;
    QSpinBox* messageMargin_;
};

}  // namespace je
