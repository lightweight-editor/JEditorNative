#include "app/Application.h"

#include "core/CrashReport.h"
#include "core/EnvironmentOverrides.h"
#include "core/Interpreter.h"
#include "core/JsonTranslator.h"
#include "core/LaunchRequest.h"
#include "core/Settings.h"
#include "ui/InputMethodCaret.h"
#include "ui/PluginJobs.h"
#include "ui/MainWindow.h"
#include "ui/RecoveryController.h"
#include "ui/SettingsDialog.h"
#include "ui/Theme.h"
#include "ui/TrayIcon.h"
#include "ui/WindowChrome.h"
#ifdef Q_OS_WIN
#include "ui/OpenWithDefault.h"
#endif

#include <QAction>
#include <QMenu>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSize>
#include <QLocale>
#include <QStringList>
#include <QTimer>

#include <array>
#include <memory>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#endif

// 靜態函式庫裡的資源要手動註冊，否則連結器會把它丟掉
// Resources in a static library must be registered by hand, or the linker drops them.
static void initResources() {
    Q_INIT_RESOURCE(i18n);
    Q_INIT_RESOURCE(branding);
}

namespace je {

namespace {

// 與 exe/JEditorNative.ico 相同的尺寸，Windows 依縮放比例挑最接近的一張
// The sizes in exe/JEditorNative.ico; Windows picks the closest one for the display scale.
constexpr std::array<int, 10> kAppIconSizes = {16, 20, 24, 32, 40, 48, 64, 96, 128, 256};

// 視窗與工作列圖示。只用 PNG：發行版不帶 imageformats 外掛，讀不了 .ico 或 SVG。
// The window and taskbar icon. PNG only: the release ships without the imageformats plugins, so
// neither .ico nor SVG would load.
QIcon applicationIcon() {
    QIcon icon;
    for (const int size : kAppIconSizes) {
        icon.addFile(QStringLiteral(":/branding/appicon/app-%1.png").arg(size), QSize(size, size));
    }
    return icon;
}

// 以 python -m jeditor_native 啟動時，工作列會把視窗歸在 python.exe 底下並顯示 Python 的圖示；
// 自己的 AppUserModelID 讓工作列改用視窗圖示，也不再跟其他 Python 程式擠在同一格。必須在任何視窗出現前設定。
// Launched as python -m jeditor_native, the taskbar would group the window under python.exe with
// Python's icon. An AppUserModelID of its own makes the taskbar use the window icon and keeps it apart
// from other Python programs. It must be set before any window appears.
void useOwnTaskbarIdentity() {
#ifdef Q_OS_WIN
    SetCurrentProcessExplicitAppUserModelID(L"JEditorNative.Editor");
#endif
}

// macOS 從 Finder 或 Dock 啟動時 PATH 只有系統資料夾，Homebrew 的 python3、git 與 AI 助理的命令列都會找不到；
// 補上登入殼層會有的資料夾。從終端機啟動時這些資料夾已在 PATH 上，順序不變。
// Started from the Finder or the Dock on macOS, PATH holds only the system folders, so Homebrew's python3, git and
// the AI assistants' command lines would not be found; the folders a login shell has are added. Launched from a
// terminal they are already on PATH and its order stays.
void useLoginToolFolders() {
#ifdef Q_OS_MACOS
    const QString path = withSearchFolders(qEnvironmentVariable("PATH"), loginToolFolders());
    qputenv("PATH", QFile::encodeName(path));
#endif
}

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
void installTranslator(QApplication& app, const PluginStartup& startup) {
    if (startup.locale == QStringLiteral("en") || startup.translations.isEmpty()) {
        return;
    }
    auto* translator = new JsonTranslator(&app);
    translator->append(startup.translations);
    QApplication::installTranslator(translator);
    QLocale::setDefault(QLocale(startup.locale));
}

}  // namespace

const char* applicationVersion() {
    return JEDITOR_VERSION;
}

namespace {

// 介面縮放要在 QApplication 建立前設定；使用者自己設了 QT_SCALE_FACTOR 時尊重它，"auto" 交給 Qt 依螢幕 DPI 處理
// The UI scale must be set before QApplication exists. A QT_SCALE_FACTOR the user set is respected,
// and "auto" leaves it to Qt's per-monitor DPI handling.
void applyUiScale(EnvironmentOverrides& overrides) {
    if (qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        return;
    }
    const std::optional<double> scale = parseUiScale(openSettings()->value(settings_keys::kUiScale).toString());
    if (scale.has_value()) {
        overrides.set("QT_SCALE_FACTOR", QByteArray::number(*scale));
    }
}

// QApplication 建好後 Qt 已讀過外掛路徑、平台與縮放：固定外掛路徑，再把環境還原給子程序
// Once QApplication exists Qt has read the plugin path, platform and scale: pin the plugin paths, then give the
// environment back to child processes.
void releaseQtEnvironment(EnvironmentOverrides& overrides) {
    QCoreApplication::setLibraryPaths(QCoreApplication::libraryPaths());
    overrides.restore();
}

/// 專案已經開在別的視窗時交給它；無人值守的執行一律自己開 / Hand over to the window that has the project open already. An
/// unattended run always opens its own.
bool isTakenByOpenWindow(const LaunchRequest& request) {
    if (qEnvironmentVariableIsSet("JEDITOR_PERF_SCRIPT") || qEnvironmentVariableIntValue("JEDITOR_EXIT_AFTER_MS") > 0) {
        return false;
    }
    return ProjectInstance::handOver(QDir(configDirectory()).filePath(QStringLiteral("instances")), request);
}

QStringList launchArguments(int argc, char** argv, ArgumentEncoding encoding) {
    if (encoding == ArgumentEncoding::Native) {
        return QApplication::arguments().mid(1);
    }
    // Qt 已移除自己的選項。Python 傳來的其餘參數是 UTF-8，不能用 Windows 的本機編碼解讀。
    // Qt has removed its options. Python supplies the remaining arguments in UTF-8, independent of the Windows code page.
    QStringList result;
    for (int i = 1; i < argc; ++i) {
        result.append(QString::fromUtf8(argv[i]));
    }
    return result;
}

void showWindow(MainWindow& window, const LaunchRequest& request) {
    window.start(request);
    // 沒有系統匣時縮到最小，使用者仍看得到有一個視窗 / Without a tray it starts minimized, so the user can still see that it is there.
    if (!request.background) {
        window.show();
    } else if (!TrayIcon::startHidden(&window)) {
        window.showMinimized();
    }
    if (const QString dumpPath = qEnvironmentVariable("JEDITOR_DUMP_ACTIONS"); !dumpPath.isEmpty()) {
        dumpActions(window, dumpPath);
    }
    // 無人值守的冒煙測試：過一段時間自動結束，可先存一張視窗截圖。用 exit() 而不是 quit()：
    // Qt 6 的 quit() 會先關閉視窗，觸發 closeEvent 寫入使用者的工作階段。
    // Unattended smoke runs: quit after a while, optionally saving a picture of the window first.
    // exit() rather than quit(): Qt 6's quit() closes the windows first, and closeEvent would write
    // the user's session.
    const QString perfScript = qEnvironmentVariable("JEDITOR_PERF_SCRIPT");
    const QString perfReport = qEnvironmentVariable("JEDITOR_PERF_REPORT");
    if (!perfScript.isEmpty() && !perfReport.isEmpty()) {
        window.runPerformanceScriptAndExit(perfScript, perfReport);
        return;
    }
    const int exitAfterMs = qEnvironmentVariableIntValue("JEDITOR_EXIT_AFTER_MS");
    if (exitAfterMs > 0) {
        QTimer::singleShot(exitAfterMs, &window, [&window] {
            const QString screenshot = qEnvironmentVariable("JEDITOR_SCREENSHOT");
            if (!screenshot.isEmpty()) {
                window.grab().save(screenshot);
            }
            QCoreApplication::exit(0);
        });
        return;
    }
#ifdef Q_OS_WIN
    // 另指設定資料夾時多半是可攜式安裝或測試，不改這個 Windows 帳號
    // With a settings folder of its own this is mostly a portable installation or a test, which leaves the Windows account alone.
    if (!qEnvironmentVariableIsSet("JEDITOR_CONFIG_DIR")) {
        open_with::start(&window);
    }
#endif
}

}  // namespace

int runApplication(int& argc, char** argv, ArgumentEncoding encoding) {
    EnvironmentOverrides overrides;
    overrides.adoptLauncherOverrides();
    applyUiScale(overrides);
#ifdef Q_OS_WIN
    // Windows 上預設用 GDI 字型引擎：顯示中日韓文字時，DirectWrite 的字型備援多吃約 35 MB 私有記憶體、
    // 啟動的 CPU 也多一倍；畫面在一般縮放下看不出差別。要彩色表情符號等 DirectWrite 功能時設
    // JEDITOR_FONT_ENGINE=directwrite；使用者自己設了 QT_QPA_PLATFORM 時一律尊重。
    // On Windows the GDI font engine is the default: with CJK text on screen, DirectWrite's font
    // fallback costs about 35 MB more private memory and twice the start-up CPU, with no visible
    // difference at normal scaling. Set JEDITOR_FONT_ENGINE=directwrite for colour emoji and other
    // DirectWrite features; a QT_QPA_PLATFORM the user set is always respected.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && qEnvironmentVariable("JEDITOR_FONT_ENGINE") != "directwrite") {
        overrides.set("QT_QPA_PLATFORM", "windows:fontengine=gdi");
    }
#endif
    useOwnTaskbarIdentity();
    useLoginToolFolders();
    QApplication app(argc, argv);
    releaseQtEnvironment(overrides);
    QApplication::setApplicationName(QStringLiteral("JEditorNative"));
    QApplication::setOrganizationName(QStringLiteral("JEditorNative"));
    QApplication::setApplicationVersion(QStringLiteral(JEDITOR_VERSION));
#ifdef Q_OS_LINUX
    // Wayland 依桌面檔名把視窗對應到工作列圖示 / Wayland matches the window to its launcher icon by the desktop file name.
    QApplication::setDesktopFileName(QStringLiteral("jeditor-native"));
#endif
    const LaunchRequest request = parseLaunchArguments(launchArguments(argc, argv, encoding), QDir::currentPath());
    if (isTakenByOpenWindow(request)) {
        return 0;
    }
    installCrashReporter(RecoveryController::reportFolder(), QByteArrayLiteral(JEDITOR_VERSION));
    initResources();
    new InputMethodCaret(app);
    QApplication::setWindowIcon(applicationIcon());
    std::unique_ptr<MainWindow> window;
    discoverPlugins(&app, [&app, &window, &request](const PluginStartup& startup) {
        ThemeManager::instance().restoreFromSettings();
        chrome::followTheme();
        installTranslator(app, startup);
        window = std::make_unique<MainWindow>();
        showWindow(*window, request);
    });
    ThemeManager::instance();
    return QApplication::exec();
}

}  // namespace je
