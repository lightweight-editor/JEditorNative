#include "app/Application.h"

#include "core/JsonTranslator.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/MainWindow.h"
#include "ui/SettingsDialog.h"
#include "ui/Theme.h"

#include <QAction>
#include <QMenu>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QLibraryInfo>
#include <QLocale>
#include <QStringList>
#include <QTimer>

// 靜態函式庫裡的資源要手動註冊，否則連結器會把它丟掉
// Resources in a static library must be registered by hand, or the linker drops them.
static void initResources() {
    Q_INIT_RESOURCE(i18n);
    Q_INIT_RESOURCE(branding);
}

namespace je {

namespace {

// 把所有選單動作與快捷鍵寫成 JSON，用來和 PyCharm 的預設鍵盤配置自動比對功能
// Write every menu action and its shortcuts as JSON, so the features can be compared with
// PyCharm's default keymap automatically.
void dumpActions(const QWidget& window, const QString& path) {
    QJsonArray actions;
    for (const QAction* action : window.findChildren<QAction*>()) {
        if (action->isSeparator() || action->text().isEmpty() || action->menu() != nullptr) {
            continue;
        }
        QJsonArray shortcuts;
        for (const QKeySequence& shortcut : action->shortcuts()) {
            shortcuts.append(shortcut.toString(QKeySequence::PortableText));
        }
        actions.append(QJsonObject{{"text", action->text().section(u'\t', 0, 0).remove(u'&')},
                                   {"name", actionKeymapName(action)},
                                   {"shortcuts", shortcuts}});
    }
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(actions).toJson());
        file.commit();
    }
}

// 介面語言：內建的翻譯表嵌在程式裡，英文不載入任何東西
// The interface language: built-in tables are embedded in the program; English loads nothing.
void installTranslator(QApplication& app) {
    const QString locale = resolveInterfaceLocale(
        openSettings()->value(QLatin1StringView(kInterfaceLanguageKey)).toString(), QLocale::system().name());
    if (locale == QStringLiteral("en")) {
        return;
    }
    auto* translator = new JsonTranslator(&app);
    translator->loadFile(QStringLiteral(":/i18n/%1.json").arg(locale));
    // 外掛的翻譯表疊在內建的上面：可以補一種新語言，也可以改內建的用詞
    // Plugin tables layer over the built-in one: they can add a language or adjust built-in wording.
    for (const PluginContribution& translation : PluginRegistry::instance().translations()) {
        if (translation.locale == locale) {
            translator->loadFile(translation.file);
        }
    }
    if (!translator->isEmpty()) {
        QApplication::installTranslator(translator);
        QLocale::setDefault(QLocale(locale));
    } else {
        delete translator;
    }
}

}  // namespace

const char* applicationVersion() {
    return JEDITOR_VERSION;
}

namespace {

// 介面縮放要在 QApplication 建立前設定；使用者自己設了 QT_SCALE_FACTOR 時尊重它，"auto" 交給 Qt 依螢幕 DPI 處理
// The UI scale must be set before QApplication exists. A QT_SCALE_FACTOR the user set is respected,
// and "auto" leaves it to Qt's per-monitor DPI handling.
void applyUiScale() {
    if (qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        return;
    }
    const std::optional<double> scale = parseUiScale(openSettings()->value(settings_keys::kUiScale).toString());
    if (scale.has_value()) {
        qputenv("QT_SCALE_FACTOR", QByteArray::number(*scale));
    }
}

}  // namespace

int runApplication(int& argc, char** argv) {
    applyUiScale();
#ifdef Q_OS_WIN
    // Windows 上預設用 GDI 字型引擎：顯示中日韓文字時，DirectWrite 的字型備援多吃約 35 MB 私有記憶體、
    // 啟動的 CPU 也多一倍；畫面在一般縮放下看不出差別。要彩色表情符號等 DirectWrite 功能時設
    // JEDITOR_FONT_ENGINE=directwrite；使用者自己設了 QT_QPA_PLATFORM 時一律尊重。
    // On Windows the GDI font engine is the default: with CJK text on screen, DirectWrite's font
    // fallback costs about 35 MB more private memory and twice the start-up CPU, with no visible
    // difference at normal scaling. Set JEDITOR_FONT_ENGINE=directwrite for colour emoji and other
    // DirectWrite features; a QT_QPA_PLATFORM the user set is always respected.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && qEnvironmentVariable("JEDITOR_FONT_ENGINE") != "directwrite") {
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=gdi");
    }
#endif
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("JEditorNative"));
    QApplication::setOrganizationName(QStringLiteral("JEditorNative"));
    QApplication::setApplicationVersion(QStringLiteral(JEDITOR_VERSION));
    // 主題、配色、元件樣式與字型都從設定讀出 / Theme, colour scheme, widget style and fonts come from the settings.
    // 外掛提供的配色先登記，設定裡選的配色才找得到
    // Plugin colour schemes are registered first, so a scheme chosen in the settings can be found.
    for (const PluginContribution& scheme : PluginRegistry::instance().colorSchemes()) {
        ThemeManager::instance().registerColorSchemeFile(scheme.file);
    }
    ThemeManager::instance().restoreFromSettings();
    initResources();
    installTranslator(app);

    MainWindow window;
    const QStringList arguments = QApplication::arguments();
    window.startWith(arguments.size() > 1 ? arguments.at(1) : QString());
    window.show();
    if (const QString dumpPath = qEnvironmentVariable("JEDITOR_DUMP_ACTIONS"); !dumpPath.isEmpty()) {
        dumpActions(window, dumpPath);
    }
    // 無人值守的冒煙測試：過一段時間自動結束，可先存一張視窗截圖。用 exit() 而不是 quit()：
    // Qt 6 的 quit() 會先關閉視窗，觸發 closeEvent 寫入使用者的工作階段。
    // Unattended smoke runs: quit after a while, optionally saving a picture of the window first.
    // exit() rather than quit(): Qt 6's quit() closes the windows first, and closeEvent would write
    // the user's session.
    const int exitAfterMs = qEnvironmentVariableIntValue("JEDITOR_EXIT_AFTER_MS");
    if (exitAfterMs > 0) {
        QTimer::singleShot(exitAfterMs, &window, [&window] {
            const QString screenshot = qEnvironmentVariable("JEDITOR_SCREENSHOT");
            if (!screenshot.isEmpty()) {
                window.grab().save(screenshot);
            }
            QCoreApplication::exit(0);
        });
    }
    return QApplication::exec();
}

}  // namespace je
