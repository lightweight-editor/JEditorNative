#pragma once

#include "core/ColorScheme.h"
#include "syntax/TreeSitterHighlighter.h"

#include <QColor>
#include <QFont>
#include <QList>
#include <QObject>
#include <QString>

class QApplication;

namespace je {

/// 目前生效的所有顏色：介面主題（視窗、面板）加上編輯器配色（編輯區、語法）。
/// Every colour in effect: the UI theme (window, panels) plus the editor colour scheme (editing
/// area, syntax).
struct Theme {
    // 介面主題 / UI theme
    bool dark = true;
    QColor windowBackground;
    QColor panelBackground;
    QColor foreground;
    QColor mutedForeground;
    QColor accent;
    QColor uiSelection;
    // 編輯器配色 / Editor colour scheme
    bool editorDark = true;
    QColor editorBackground;
    QColor editorForeground;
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
    QColor breakpoint;
    QColor executionLine;
    QColor vcsAdded;
    QColor vcsModified;
    QColor vcsDeleted;
    QColor consoleBackground;
    TokenFormats tokens;
};

/// 介面主題的名稱與 id / The id and name of a UI theme.
struct UiThemeInfo {
    QString id;
    QString name;
};

/// 介面元件樣式（Fusion、Windows 11、Windows）/ Widget styles: Fusion, Windows 11 and Windows.
struct WidgetStyleInfo {
    QString id;
    QString name;
};

/// 主題、配色、字型與縮放的唯一管理者；改變時發出訊號，元件在繪製時讀取目前的顏色。
/// The single owner of themes, colour schemes, fonts and zoom. It signals changes; widgets read the
/// current colours when they paint.
class ThemeManager : public QObject {
    Q_OBJECT

public:
    static constexpr char kSystemThemeId[] = "system";
    static constexpr char kDefaultThemeId[] = "feather";
    static constexpr QRgb kFeatherAccent = 0x58e1c1;
    static constexpr char kDefaultStyleId[] = "fusion";

    static ThemeManager& instance();

    const Theme& theme() const { return theme_; }

    QList<UiThemeInfo> uiThemes() const;
    QList<WidgetStyleInfo> widgetStyles() const;
    /// 內建與登錄過的配色 / The built-in and registered schemes.
    const QList<ColorScheme>& colorSchemes() const { return schemes_; }

    /// 使用者選的主題 id（可能是 "system"）/ The theme id the user chose (possibly "system").
    QString uiThemeId() const { return uiThemeId_; }
    /// 使用者選的配色 id；空字串表示跟著主題 / The chosen scheme id; empty means "match the theme".
    QString colorSchemeId() const { return schemeId_; }
    QString effectiveSchemeId() const;
    QString widgetStyleId() const { return styleId_; }

    void setUiTheme(const QString& id);
    void setColorScheme(const QString& id);
    /// 立即套用元件樣式（Qt 支援執行中換樣式）/ Apply a widget style now; Qt supports switching at run time.
    void setWidgetStyle(const QString& id);

    /// 登錄一個 .icls 或 .json 配色檔（外掛與使用者資料夾用）；回傳 id，失敗時回傳空字串。
    /// Register a .icls or .json scheme file (for plugins and the user folder); returns its id, or an
    /// empty string on failure.
    QString registerColorSchemeFile(const QString& path, QString* error = nullptr);
    /// 把配色檔複製到使用者的 colors 資料夾並登錄 / Copy a scheme file into the user's colors folder and register it.
    QString importColorScheme(const QString& path, QString* error = nullptr);
    /// 使用者配色資料夾：<設定資料夾>/colors / The user's scheme folder, <config dir>/colors.
    static QString userSchemeDirectory();

    QFont editorFont() const;
    QFont baseEditorFont() const { return editorFont_; }
    void setEditorFont(const QString& family, int pointSize);
    void setUiFont(const QString& family, int pointSize);
    /// 只套用不寫入設定（啟動時用）/ Apply without writing the settings (used at start-up).
    void applyUiFont(const QString& family, int pointSize, bool restyle);

private:
    void installUiFont() const;

public:
    void zoomIn();
    void zoomOut();
    void resetZoom();
    /// 整個介面縮放（PyCharm 的 Zoom IDE，Alt+Shift+= / - / 0）：只在這次執行有效，不寫入設定。
    /// Zoom the whole interface (PyCharm's Zoom IDE, Alt+Shift+= / - / 0): for this run only, not saved.
    void zoomUi(int steps);
    void resetUiZoom();
    int zoom() const { return zoom_; }

    /// 從設定讀出並套用全部外觀（啟動時呼叫一次）/ Read and apply every appearance setting (once at start-up).
    void restoreFromSettings();

signals:
    void themeChanged();
    void editorFontChanged();

private:
    ThemeManager();
    void rebuild();
    void applyPalette() const;
    void followSystemScheme();
    QString resolvedThemeId() const;
    void loadUserSchemes();

    Theme theme_;
    QList<ColorScheme> schemes_;
    QString uiThemeId_ = QLatin1StringView(kDefaultThemeId);
    QString schemeId_;
    QString styleId_ = QLatin1StringView(kDefaultStyleId);
    QFont editorFont_;
    QFont uiFont_;
    int uiZoom_ = 0;
    int zoom_ = 0;
};

/// 目前的顏色 / The colours in effect.
const Theme& currentTheme();

/// 舊名稱，留著讓既有程式照常編譯 / The old name, kept so existing code still compiles.
inline const Theme& darkTheme() {
    return currentTheme();
}

/// 等寬的編輯器字型（含縮放）/ The monospace editor font, zoom included.
QFont editorFont();

/// 套用主題調色盤；不用大型樣式表，換主題與建立元件都比較快。
/// Apply the theme palette; no large style sheet, so theming and widget creation stay fast.
void applyApplicationTheme(QApplication& app, const Theme& theme);

/// 由配色做出語法格式 / Build the syntax formats of a scheme.
TokenFormats tokenFormatsFor(const ColorScheme& scheme);

}  // namespace je
