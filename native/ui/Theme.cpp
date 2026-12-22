#include "ui/Theme.h"

#include "core/BackgroundTasks.h"
#include "core/PluginFiles.h"
#include "core/Settings.h"
#include "core/UiTones.h"

#include <QApplication>
#include <QFutureWatcher>
#include <QPointer>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QFontDatabase>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

#include "ui/AdaptiveStyle.h"
#include <QStyleHints>

#include <algorithm>

namespace je {

static_assert(kSchemeTokenCount == static_cast<int>(TokenStyle::Count), "scheme tokens must follow TokenStyle");

namespace {

// 預設字型比 Qt 的系統字型大：使用者覺得原本的 9 點與 11 點太小
// Default fonts larger than Qt's system font: the user found the former 9 and 11 points too small.
constexpr int kDefaultEditorPointSize = 13;
constexpr int kDefaultUiPointSize = 11;
constexpr int kMinimumPointSize = 6;
constexpr int kMaximumPointSize = 72;

QColor rgb(quint32 value) {
    return QColor::fromRgb(static_cast<QRgb>(value));
}

QColor schemeColor(const ColorScheme& scheme, SchemeColor which) {
    const quint32 value = scheme.color(which);
    if (value != kNoColor) {
        return rgb(value);
    }
    // 沒設定的顏色用編輯區背景或前景補上 / Unset colours fall back to the editing area's background or text.
    const bool background = which == SchemeColor::GutterBackground || which == SchemeColor::ConsoleBackground;
    return rgb(scheme.color(background ? SchemeColor::EditorBackground : SchemeColor::EditorForeground));
}

// 兩色的中間色，用於交錯列底色 / The colour halfway between two, for alternating rows.
QColor halfway(const QColor& first, const QColor& second) {
    return QColor((first.red() + second.red()) / 2, (first.green() + second.green()) / 2, (first.blue() + second.blue()) / 2);
}

void applyTones(Theme& theme, const UiTones& tones) {
    theme.border = rgb(tones.border);
    theme.outline = rgb(tones.outline);
    theme.hover = rgb(tones.hover);
    theme.pressed = rgb(tones.pressed);
    theme.raised = rgb(tones.raised);
    theme.control = rgb(tones.control);
    theme.controlHover = rgb(tones.controlHover);
    theme.accentText = rgb(tones.accentText);
    theme.selectionText = rgb(tones.selectionText);
    theme.link = rgb(tones.link);
    theme.success = rgb(tones.success);
    theme.warning = rgb(tones.warning);
    theme.error = rgb(tones.error);
    theme.info = rgb(tones.info);
}

QFont defaultEditorFont() {
    static const QStringList preferred = {"JetBrains Mono", "Cascadia Mono", "Consolas", "DejaVu Sans Mono", "Menlo"};
    const QStringList families = QFontDatabase::families();
    for (const QString& family : preferred) {
        if (families.contains(family)) {
            QFont font(family);
            font.setPointSize(kDefaultEditorPointSize);
            font.setStyleHint(QFont::Monospace);
            return font;
        }
    }
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(kDefaultEditorPointSize);
    return font;
}

// 程式啟動時的系統介面字型，使用者清掉自訂字型時回到它 / The system UI font at start-up, restored when the user clears theirs.
QFont& systemUiFont() {
    static QFont font = QApplication::font();
    return font;
}

QString styleKey(const QString& id) {
    if (id == QStringLiteral("windows11")) {
        return QStringLiteral("windows11");
    }
    return id == QStringLiteral("windows") ? QStringLiteral("Windows") : QStringLiteral("Fusion");
}

}  // namespace

TokenFormats tokenFormatsFor(const ColorScheme& scheme) {
    TokenFormats formats;
    const quint32 text = scheme.color(SchemeColor::EditorForeground);
    for (std::size_t i = 1; i < formats.size(); ++i) {
        const SchemeToken& token = scheme.tokens[i];
        QTextCharFormat format;
        format.setForeground(rgb(token.foreground != kNoColor ? token.foreground : text));
        if (token.background != kNoColor) {
            format.setBackground(rgb(token.background));
        }
        if (token.bold) {
            format.setFontWeight(QFont::Bold);
        }
        format.setFontItalic(token.italic);
        formats[i] = format;
    }
    return formats;
}

ThemeManager::ThemeManager() : catalog_(builtinAppearance()), editorFont_(defaultEditorFont()) {
    systemUiFont();
    if (qGuiApp != nullptr) {
        // 「與作業系統同步」：系統切換深淺色時跟著換 / "Sync with OS": follow the system's light/dark switch.
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &ThemeManager::followSystemScheme);
    }
    rebuild();
}

ThemeManager& ThemeManager::instance() {
    static ThemeManager* manager = new ThemeManager;
    return *manager;
}

QList<UiThemeInfo> ThemeManager::uiThemes() const {
    QList<UiThemeInfo> themes;
    for (const auto& item : catalog_.themes) {
        themes.append({item.id, item.name});
    }
    themes.append({QLatin1StringView(kSystemThemeId), tr("Sync with OS")});
    return themes;
}

QList<WidgetStyleInfo> ThemeManager::widgetStyles() const {
    QList<WidgetStyleInfo> styles = {{QStringLiteral("fusion"), tr("Fusion (flat, follows the theme)")}};
    const QStringList available = QStyleFactory::keys();
    if (available.contains(QStringLiteral("windows11"), Qt::CaseInsensitive)) {
        styles.append({QStringLiteral("windows11"), tr("Windows 11")});
    }
    styles.append({QStringLiteral("windows"), tr("Windows Classic")});
    return styles;
}

QString ThemeManager::resolvedThemeId() const {
    if (uiThemeId_ != QLatin1StringView(kSystemThemeId)) {
        return uiThemeId_;
    }
    const bool light = qGuiApp != nullptr && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
    return light ? QStringLiteral("islands-light") : QStringLiteral("islands-dark");
}

QString ThemeManager::effectiveSchemeId() const {
    if (!schemeId_.isEmpty()) {
        for (const ColorScheme& scheme : catalog_.schemes) {
            if (scheme.id == schemeId_) {
                return schemeId_;
            }
        }
    }
    const auto& ui = catalog_.theme(resolvedThemeId());
    for (const auto& scheme : catalog_.schemes) {
        if (scheme.id == ui.scheme) {
            return ui.scheme;
        }
    }
    return ui.dark ? QStringLiteral("dark") : QStringLiteral("light");
}

void ThemeManager::followSystemScheme() {
    if (uiThemeId_ == QLatin1StringView(kSystemThemeId)) {
        rebuild();
    }
}

void ThemeManager::rebuild() {
    const auto& ui = catalog_.theme(resolvedThemeId());
    const QString schemeId = effectiveSchemeId();
    const auto found = std::find_if(catalog_.schemes.cbegin(), catalog_.schemes.cend(), [&schemeId](const ColorScheme& scheme) { return scheme.id == schemeId; });
    const ColorScheme& scheme = found != catalog_.schemes.cend() ? *found : builtinColorSchemes().first();
    Theme theme;
    theme.dark = ui.dark;
    theme.windowBackground = rgb(ui.window);
    theme.panelBackground = rgb(ui.panel);
    theme.foreground = rgb(ui.foreground);
    theme.mutedForeground = rgb(ui.muted);
    theme.accent = rgb(ui.accent);
    theme.uiSelection = rgb(ui.selection);
    applyTones(theme, uiTones(ui));
    theme.editorDark = scheme.dark;
    theme.editorBackground = schemeColor(scheme, SchemeColor::EditorBackground);
    theme.editorForeground = schemeColor(scheme, SchemeColor::EditorForeground);
    theme.currentLine = schemeColor(scheme, SchemeColor::CurrentLine);
    theme.selection = schemeColor(scheme, SchemeColor::Selection);
    theme.lineNumber = schemeColor(scheme, SchemeColor::LineNumber);
    theme.lineNumberCurrent = schemeColor(scheme, SchemeColor::LineNumberCurrent);
    theme.gutterBackground = schemeColor(scheme, SchemeColor::GutterBackground);
    theme.matchingBracket = schemeColor(scheme, SchemeColor::MatchingBracket);
    theme.searchHit = schemeColor(scheme, SchemeColor::SearchHit);
    theme.errorUnderline = schemeColor(scheme, SchemeColor::ErrorUnderline);
    theme.warningUnderline = schemeColor(scheme, SchemeColor::WarningUnderline);
    theme.infoUnderline = schemeColor(scheme, SchemeColor::InfoUnderline);
    theme.breakpoint = schemeColor(scheme, SchemeColor::Breakpoint);
    theme.executionLine = schemeColor(scheme, SchemeColor::ExecutionLine);
    theme.vcsAdded = schemeColor(scheme, SchemeColor::VcsAdded);
    theme.vcsModified = schemeColor(scheme, SchemeColor::VcsModified);
    theme.vcsDeleted = schemeColor(scheme, SchemeColor::VcsDeleted);
    theme.consoleBackground = schemeColor(scheme, SchemeColor::ConsoleBackground);
    theme.tokens = tokenFormatsFor(scheme);
    theme_ = theme;
    applyPalette();
    emit themeChanged();
}

void ThemeManager::applyPalette() const {
    if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
        applyApplicationTheme(*app, theme_);
    }
}

void ThemeManager::setUiTheme(const QString& id) {
    uiThemeId_ = id;
    openSettings()->setValue(settings_keys::kAppearanceTheme, id);
    rebuild();
}

void ThemeManager::setColorScheme(const QString& id) {
    schemeId_ = id;
    openSettings()->setValue(settings_keys::kAppearanceScheme, id);
    rebuild();
}

void ThemeManager::setWidgetStyle(const QString& id) {
    styleId_ = id;
    openSettings()->setValue(settings_keys::kAppearanceStyle, id);
    QStyle* style = QStyleFactory::create(styleKey(id));
    if (style == nullptr) {
        style = QStyleFactory::create(QStringLiteral("Fusion"));
    }
    // 包一層會跟著字型縮放的樣式 / Wrap it in a style that scales with the font.
    // 先換字型再建樣式（樣式的尺寸由字型算出），換完再套一次（換樣式會重新載入平台的字型）
    // Font first, since the style's sizes derive from it; then again, because a style change reloads
    // the platform's fonts.
    installUiFont();
    QApplication::setStyle(new AdaptiveStyle(style));
    installUiFont();
    // 換樣式後重新套用調色盤，避免樣式自帶的調色盤蓋掉主題
    // Re-apply the palette after a style change so the style's own palette does not override the theme.
    applyPalette();
    emit themeChanged();
}

QString ThemeManager::userSchemeDirectory() {
    return configDirectory() + QStringLiteral("/colors");
}

void ThemeManager::replaceCatalog(AppearanceCatalog catalog) {
    if (catalog_ == catalog) {
        return;
    }
    catalog_ = std::move(catalog);
    rebuild();
    emit catalogChanged();
}

void ThemeManager::importColorScheme(const QString& path, QObject* observer,
                                     std::function<void(const QString&, const QString&)> done) {
    struct ImportResult {
        std::optional<ColorScheme> scheme;
        QString error;
    };
    auto* watcher = new QFutureWatcher<ImportResult>(QCoreApplication::instance());
    const auto token = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::instance().watch(watcher, tr("Importing color scheme…"), [token] { token->store(true); });
    connect(watcher, &QObject::destroyed, [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, token, owner = QPointer<QObject>(observer), done = std::move(done)] {
        auto result = watcher->future().takeResult();
        watcher->deleteLater();
        if (result.scheme) {
            catalog_.addScheme(*result.scheme);
            if (effectiveSchemeId() == result.scheme->id) {
                rebuild();
            }
            emit catalogChanged();
        }
        if (owner && done && !token->load()) {
            done(result.scheme ? result.scheme->id : QString(), result.error);
        }
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [path, token] {
        ImportResult result;
        result.scheme = importSchemeFile(path, userSchemeDirectory(), *token, &result.error);
        return result;
    }));
}

QFont ThemeManager::editorFont() const {
    QFont font = editorFont_;
    font.setPointSize(std::clamp(editorFont_.pointSize() + zoom_, kMinimumPointSize, kMaximumPointSize));
    return font;
}

void ThemeManager::setEditorFont(const QString& family, int pointSize) {
    QFont font = family.isEmpty() ? defaultEditorFont() : QFont(family);
    font.setStyleHint(QFont::Monospace);
    font.setPointSize(pointSize > 0 ? pointSize : kDefaultEditorPointSize);
    editorFont_ = font;
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(settings_keys::kEditorFontFamily, family);
    settings->setValue(settings_keys::kEditorFontSize, pointSize);
    emit editorFontChanged();
}

void ThemeManager::applyUiFont(const QString& family, int pointSize, bool restyle) {
    uiFont_ = systemUiFont();
    if (!family.isEmpty()) {
        uiFont_.setFamily(family);
    }
    uiFont_.setPointSize(std::clamp((pointSize > 0 ? pointSize : kDefaultUiPointSize) + uiZoom_, kMinimumPointSize, kMaximumPointSize));
    // 圖示等尺寸由字型推算，字型變了就重建樣式；setWidgetStyle 也會重新套用字型
    // Icon and other sizes follow the font, so rebuild the style; setWidgetStyle also re-applies the font.
    if (restyle) {
        setWidgetStyle(styleId_);
    }
}

void ThemeManager::zoomUi(int steps) {
    const int current = uiFont_.pointSize();
    const int target = std::clamp(current + steps, kMinimumPointSize, kMaximumPointSize);
    if (target == current) {
        return;
    }
    uiZoom_ += target - current;
    uiFont_.setPointSize(target);
    setWidgetStyle(styleId_);
}

void ThemeManager::resetUiZoom() {
    if (uiZoom_ != 0) {
        zoomUi(-uiZoom_);
    }
}

void ThemeManager::installUiFont() const {
    QApplication::setFont(uiFont_);
    // Windows 的平台主題替選單、標題、狀態列等另外設了字型，會蓋過程式字型；換樣式時還會重新載入，
    // 所以每次換樣式之後都要再套一次
    // Windows' platform theme gives menus, headers, the status bar and others fonts of their own,
    // which win over the application font and are reloaded on every style change; so this runs
    // again after each style change.
    static const char* const kClassesWithOwnFont[] = {
        "QMenuBar", "QMenu", "QHeaderView", "QStatusBar", "QDockWidget", "QDockWidgetTitle", "QTipLabel",
        "QMessageBox", "QToolButton", "QTabBar", "QComboBox", "QAbstractItemView", "QLabel", "QGroupBox",
    };
    for (const char* className : kClassesWithOwnFont) {
        QApplication::setFont(uiFont_, className);
    }
}

void ThemeManager::setUiFont(const QString& family, int pointSize) {
    applyUiFont(family, pointSize, true);
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(settings_keys::kUiFontFamily, family);
    settings->setValue(settings_keys::kUiFontSize, pointSize);
}

void ThemeManager::zoomIn() {
    if (editorFont_.pointSize() + zoom_ < kMaximumPointSize) {
        ++zoom_;
        emit editorFontChanged();
    }
}

void ThemeManager::zoomOut() {
    if (editorFont_.pointSize() + zoom_ > kMinimumPointSize) {
        --zoom_;
        emit editorFontChanged();
    }
}

void ThemeManager::resetZoom() {
    if (zoom_ != 0) {
        zoom_ = 0;
        emit editorFontChanged();
    }
}

void ThemeManager::restoreFromSettings() {
    const std::unique_ptr<QSettings> settings = openSettings();
    uiThemeId_ = settings->value(settings_keys::kAppearanceTheme, QLatin1StringView(kDefaultThemeId)).toString();
    schemeId_ = settings->value(settings_keys::kAppearanceScheme).toString();
    const QString style = settings->value(settings_keys::kAppearanceStyle, QLatin1StringView(kDefaultStyleId)).toString();
    const QString editorFamily = settings->value(settings_keys::kEditorFontFamily).toString();
    const int editorSize = settings->value(settings_keys::kEditorFontSize, 0).toInt();
    const QString uiFamily = settings->value(settings_keys::kUiFontFamily).toString();
    const int uiSize = settings->value(settings_keys::kUiFontSize, 0).toInt();
    if (!editorFamily.isEmpty() || editorSize > 0) {
        editorFont_ = editorFamily.isEmpty() ? defaultEditorFont() : QFont(editorFamily);
        editorFont_.setStyleHint(QFont::Monospace);
        editorFont_.setPointSize(editorSize > 0 ? editorSize : kDefaultEditorPointSize);
    }
    // 樣式在下面才建，這裡只記下字型 / The style is built below; only remember the font here.
    applyUiFont(uiFamily, uiSize, false);
    setWidgetStyle(style);
    rebuild();
}

const Theme& currentTheme() {
    return ThemeManager::instance().theme();
}

QFont editorFont() {
    return ThemeManager::instance().editorFont();
}

void applyApplicationTheme(QApplication& app, const Theme& theme) {
    // 由按鈕與視窗色推出陰影、邊框等衍生色，深淺主題都自然 / Derive shadows and borders from the button and window colours.
    QPalette palette(theme.windowBackground, theme.windowBackground);
    const QColor alternate = halfway(theme.panelBackground, theme.windowBackground);
    palette.setColor(QPalette::Window, theme.windowBackground);
    palette.setColor(QPalette::WindowText, theme.foreground);
    palette.setColor(QPalette::Base, theme.panelBackground);
    palette.setColor(QPalette::AlternateBase, alternate);
    palette.setColor(QPalette::Text, theme.foreground);
    palette.setColor(QPalette::Button, theme.control);
    palette.setColor(QPalette::ButtonText, theme.foreground);
    palette.setColor(QPalette::BrightText, theme.dark ? QColor(Qt::white) : QColor(Qt::black));
    palette.setColor(QPalette::Highlight, theme.uiSelection);
    palette.setColor(QPalette::HighlightedText, theme.selectionText);
    // 立體邊框用的角色也換成平面的色調，底下的 Fusion 與 Windows 樣式才不會畫出突兀的線
    // The bevel roles take flat tones too, so the underlying Fusion or Windows style draws no stray lines.
    palette.setColor(QPalette::Mid, theme.border);
    palette.setColor(QPalette::Midlight, theme.controlHover);
    palette.setColor(QPalette::Light, theme.outline);
    palette.setColor(QPalette::Dark, theme.border);
    palette.setColor(QPalette::ToolTipBase, theme.raised);
    palette.setColor(QPalette::ToolTipText, theme.foreground);
    palette.setColor(QPalette::PlaceholderText, theme.mutedForeground);
    palette.setColor(QPalette::Link, theme.link);
    palette.setColor(QPalette::Accent, theme.accent);
    palette.setColor(QPalette::Disabled, QPalette::Text, theme.mutedForeground);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, theme.mutedForeground);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, theme.mutedForeground);
    app.setPalette(palette);
}

}  // namespace je
