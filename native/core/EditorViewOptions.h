#pragma once

#include <QList>
#include <QSettings>
#include <QStringList>

namespace je {

/// 編輯器的外觀選項，對應 PyCharm 的 Settings › Editor › General / Appearance / Inlay Hints。
/// The editor's view options, as in PyCharm's Settings › Editor › General, Appearance and Inlay Hints.
struct EditorViewOptions {
    static constexpr int kDefaultRightMargin = 120;
    static constexpr int kDefaultStickyLines = 5;

    int rightMargin = kDefaultRightMargin;
    QList<int> visualGuides;
    bool showWhitespace = false;
    bool showLineNumbers = true;
    bool indentGuides = true;
    bool methodSeparators = false;
    bool breadcrumbs = true;
    bool stickyLines = true;
    int stickyLineLimit = kDefaultStickyLines;
    bool inlayHints = true;
    bool inlayTypes = true;
    bool inlayParameters = false;
    bool runGutter = true;
    bool spelling = true;
    bool injections = true;
    bool codeVision = false;
    /// 用語言伺服器的結果上色參數、類別與常數 / Colour parameters, classes and constants by what the language server knows.
    bool semanticColors = true;
    /// JEditor 的 Minimap，預設關閉 / JEditor's minimap, off by default.
    bool minimap = false;
    QStringList acceptedWords;

    friend bool operator==(const EditorViewOptions&, const EditorViewOptions&) = default;
};

EditorViewOptions loadEditorViewOptions(const QSettings& settings);
void saveEditorViewOptions(QSettings& settings, const EditorViewOptions& options);

}  // namespace je
