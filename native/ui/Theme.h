#pragma once

#include "syntax/TreeSitterHighlighter.h"

#include <QColor>
#include <QFont>

class QApplication;

namespace je {

/// 編輯器與視窗用到的所有顏色 / Every colour the editor and the window use.
struct Theme {
    QColor windowBackground;
    QColor panelBackground;
    QColor editorBackground;
    QColor foreground;
    QColor mutedForeground;
    QColor currentLine;
    QColor selection;
    QColor lineNumber;
    QColor lineNumberCurrent;
    QColor gutterBackground;
    QColor matchingBracket;
    QColor searchHit;
    QColor errorUnderline;
    QColor warningUnderline;
    QColor infoUnderline;
    QColor accent;
    QColor breakpoint;
    QColor executionLine;
    QColor vcsAdded;
    QColor vcsModified;
    QColor vcsDeleted;
    TokenFormats tokens;
};

/// 內建的深色主題 / The built-in dark theme.
const Theme& darkTheme();

/// 等寬的編輯器字型（系統上有什麼就用什麼）/ The monospace editor font, from what the system has.
QFont editorFont();

/// 以調色盤套用主題；不用大型樣式表，換主題與建立元件都比較快。
/// Apply the theme through the palette; no large style sheet, so theming and widget creation stay fast.
void applyApplicationTheme(QApplication& app, const Theme& theme);

}  // namespace je
