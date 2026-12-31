#include "core/LaunchRequest.h"
#include "ui/ExplorerExtension.h"
#include "ui/ExplorerMenu.h"
#include "ui/FileAssociations.h"
#include "ui/NotificationCenter.h"
#include "ui/OpenWithDefault.h"
#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QFutureWatcher>
#include <QOperatingSystemVersion>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>
#include <qt_windows.h>

namespace {

constexpr int kChildMs = 90000;
constexpr int kStartMs = 30000;
// 比啟動後的等待長一點 / A little longer than the wait after a start.
constexpr int kStaysOffMs = 4000;

/// 這個行程的 HKCU 只指向測試專用的機碼，真正的檔案總管不受影響。只能在子行程裡用。
/// Points this process's HKCU at a key of its own, so the real File Explorer stays untouched. For child processes only.
class IsolatedRegistry {
public:
    IsolatedRegistry() {
        ready_ = RegCreateKeyExW(HKEY_CURRENT_USER, root_.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key_, nullptr) == ERROR_SUCCESS
                 && RegOverridePredefKey(HKEY_CURRENT_USER, key_) == ERROR_SUCCESS;
    }
    ~IsolatedRegistry() {
        RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        RegCloseKey(key_);
        RegDeleteTreeW(HKEY_CURRENT_USER, root_.c_str());
    }
    Q_DISABLE_COPY_MOVE(IsolatedRegistry)
    bool ready() const { return ready_; }
    HKEY key() const { return key_; }

private:
    std::wstring root_ = (QStringLiteral("Software\\JEditorNativeTest-") + QUuid::createUuid().toString()).toStdWString();
    HKEY key_ = nullptr;
    bool ready_ = false;
};

}  // namespace

class TestExplorerMenu : public QObject {
    Q_OBJECT

    using Extension = je::ExplorerExtension;
    using Registration = Extension::Registration;
    using Result = Extension::Result;

private slots:
    void installOnceOnWindows11() {
        QTemporaryDir folder;
        const QString app = folder.filePath("編輯器 & O'Brien/JEditorNative.exe");
        const QString package = folder.filePath("編輯器 & O'Brien/Explorer/JEditorExplorer.msix");
        QVERIFY(QDir().mkpath(QFileInfo(package).path()));
        QFile file(package);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();

        QStringList installs;
        auto state = Registration::Missing;
        const auto registration = [&] { return state; };
        const auto install = [&](const QString& path) {
            installs.append(path);
            state = Registration::Present;
            return Result::Installed;
        };
        QCOMPARE(Extension::ensureInstalled(app, false, registration, install), Result::Unavailable);
        QVERIFY(installs.isEmpty());
        QCOMPARE(Extension::ensureInstalled(app, true, registration, install), Result::Installed);
        QCOMPARE(Extension::ensureInstalled(app, true, registration, install), Result::AlreadyInstalled);
        QCOMPARE(installs, QStringList{package});
    }

    void failedOrCancelledInstallation() {
        QTemporaryDir folder;
        const QString app = folder.filePath("JEditorNative.exe");
        const auto missing = [] { return Registration::Missing; };
        const auto denied = [](const QString&) { return Result::Cancelled; };
        QCOMPARE(Extension::ensureInstalled(app, true, missing, denied), Result::Unavailable);
        QVERIFY(QDir(folder.path()).mkdir("Explorer"));
        QFile file(folder.filePath("Explorer/JEditorExplorer.msix"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QCOMPARE(Extension::ensureInstalled(app, true, missing, denied), Result::Cancelled);
        QCOMPARE(Extension::ensureInstalled(app, true, [] { return Registration::Error; }, denied), Result::Failed);
        QCOMPARE(Extension::ensureInstalled(app, true, missing, [](const QString&) { return Result::Installed; }),
                 Result::Failed);
    }

    void onlyRegisterTheEditor() {
        QVERIFY(!je::ExplorerMenu("python.exe").isAvailable());
        QVERIFY(!je::ExplorerMenu("C:/Python/python.exe").isAvailable());
        QVERIFY(!je::ExplorerMenu("JEditorNative.exe").isAvailable());
        QVERIFY(je::ExplorerMenu("C:/程式/JEditor Native/JEditorNative.exe").isAvailable());
    }

    void settingsRegisterTheCurrentCopy() {
        QTemporaryDir folder;
        const QString path = folder.filePath("編輯器 測試/JEditorNative.exe");
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), path));
        QProcess child;
        child.start(path, {"isolatedSettings", "isolatedOpenWith", "isolatedStart"});
        QVERIFY(child.waitForFinished(kChildMs));
        const QByteArray output = child.readAllStandardOutput() + child.readAllStandardError();
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());
    }

    void isolatedSettings() {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        if (!je::ExplorerMenu(exe).isAvailable()) {
            je::GeneralSettingsPage page;
            QVERIFY(!page.findChild<QCheckBox*>("explorerMenu"));
            return;
        }
        const IsolatedRegistry registry;
        QVERIFY(registry.ready());
        const HKEY key = registry.key();
        const je::ExplorerMenu menu(exe);
        je::GeneralSettingsPage page;
        auto* box = page.findChild<QCheckBox*>("explorerMenu");
        QVERIFY(box && !box->isChecked());
        const auto jobs = [] { return qApp->findChildren<QFutureWatcherBase*>(Qt::FindDirectChildrenOnly); };
        const auto before = jobs();
        box->click();
        QVERIFY(!menu.isEnabled());
        QCOMPARE(jobs(), before);
        page.apply();
        QVERIFY(menu.isEnabled());
        const auto after = jobs();
        const bool windows11 = QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11;
        QCOMPARE(after.size(), before.size() + (windows11 ? 1 : 0));
        page.apply();
        QCOMPARE(jobs(), after);
        je::GeneralSettingsPage reopened;
        QVERIFY(reopened.findChild<QCheckBox*>("explorerMenu")->isChecked());
        QSettings verb("HKEY_CURRENT_USER\\Software\\Classes\\*\\shell\\JEditorNative", QSettings::NativeFormat);
        QCOMPARE(verb.value(".").toString(), QString("Open with JEditor Native"));
        QCOMPARE(verb.value("Icon").toString(), u'"' + exe + u'"');
        QCOMPARE(verb.value("MultiSelectModel").toString(), QString("Single"));
        const QString command = verb.value("command/.").toString();
        QCOMPARE(command, u'"' + exe + QStringLiteral("\" \"%1\""));
        QTemporaryDir project;
        QFile file(project.filePath("測試 & demo.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        const auto arguments = QProcess::splitCommand(QString(command).replace("%1", QDir::toNativeSeparators(file.fileName())));
        QCOMPARE(arguments.first(), exe);
        QCOMPARE(je::parseLaunchArguments(arguments.mid(1), project.path()).path, file.fileName());
        box->click();
        page.apply();
        QVERIFY(!menu.isEnabled());
        QTRY_COMPARE(jobs(), before);
        QCOMPARE(RegGetValueW(key, L"Software\\Classes\\*\\shell\\JEditorNative", nullptr, RRF_RT_REG_SZ, nullptr, nullptr, nullptr), ERROR_FILE_NOT_FOUND);
    }

    void isolatedOpenWith() {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        if (!je::ExplorerMenu(exe).isAvailable()) {
            je::GeneralSettingsPage page;
            QVERIFY(!page.findChild<QCheckBox*>("openWith"));
            return;
        }
        const IsolatedRegistry registry;
        QVERIFY(registry.ready());
        const je::FileAssociations associations(exe);
        je::open_with::setWanted(true);
        je::GeneralSettingsPage page;
        auto* box = page.findChild<QCheckBox*>("openWith");
        auto* choose = page.findChild<QPushButton*>("defaultApps");
        QVERIFY(box && choose && !box->isChecked() && !choose->isEnabled());
        page.apply();
        // 沒改勾選就不算拒絕 / Applying without touching the box does not count as a refusal.
        QVERIFY(!associations.isEnabled() && je::open_with::isWanted());
        box->click();
        QVERIFY(!associations.isEnabled() && !choose->isEnabled());
        page.apply();
        QVERIFY(associations.isEnabled() && choose->isEnabled());
        const QStringList all = associations.extensions();
        QVERIFY(all.contains("md") && all.contains("html") && all.contains("py") && !all.contains("bat"));
        // 語言外掛增加後再套用，清單會補上 / Applying again after the languages changed brings the list up to date.
        QVERIFY(associations.enable({"md"}, "old"));
        page.apply();
        QCOMPARE(associations.extensions(), all);
        QVERIFY(je::GeneralSettingsPage().findChild<QCheckBox*>("openWith")->isChecked());
        box->click();
        page.apply();
        QVERIFY(!associations.isEnabled() && !choose->isEnabled());
        QVERIFY(associations.extensions().isEmpty());
        QVERIFY(!je::open_with::isWanted());
        box->click();
        page.apply();
        QVERIFY(associations.isEnabled() && je::open_with::isWanted());
    }

    void isolatedStart() {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        QWidget window;
        je::NotificationCenter center(&window);
        if (!je::ExplorerMenu(exe).isAvailable()) {
            return;
        }
        const IsolatedRegistry registry;
        QVERIFY(registry.ready());
        const je::FileAssociations associations(exe);
        je::open_with::setWanted(true);
        je::open_with::start(&window);
        QVERIFY(!associations.isEnabled());
        QTRY_COMPARE_WITH_TIMEOUT(center.log().entries().size(), 1, kStartMs);
        QVERIFY(associations.isEnabled() && associations.extensions().contains("md"));
        // 從通知關掉後，下次啟動不會加回去 / Turned off from the notification, it stays off at the next start.
        center.runAction(center.log().entries().constFirst().id, 1);
        QVERIFY(!associations.isEnabled() && !je::open_with::isWanted());
        je::open_with::start(&window);
        QTest::qWait(kStaysOffMs);
        QVERIFY(!associations.isEnabled());
        QCOMPARE(center.log().entries().size(), 1);
    }

    void theFirstStartRegistersUnlessAnotherCopyDoes() {
        const QString base = QStringLiteral("Software\\JEditorNativeTest-") + QUuid::createUuid().toString();
        const auto cleanup = qScopeGuard([&] { RegDeleteTreeW(HKEY_CURRENT_USER, base.toStdWString().c_str()); });
        QTemporaryDir folder;
        const QString installed = folder.filePath("installed/JEditorNative.exe");
        QVERIFY(QDir().mkpath(QFileInfo(installed).path()));
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), installed));
        const je::FileAssociations first(installed, base);
        QVERIFY(je::open_with::registerIfNeeded(first, {"html", "md"}, "說明"));
        QVERIFY(first.isEnabled());
        // 只有第一次要通知；之後只補上新的類型 / Only the first time is announced; later starts just add new types.
        QVERIFY(!je::open_with::registerIfNeeded(first, {"html", "md"}, "說明"));
        QVERIFY(!je::open_with::registerIfNeeded(first, {"html", "kt", "md"}, "說明"));
        QCOMPARE(first.extensions(), QStringList({"html", "kt", "md"}));

        const je::FileAssociations other(folder.filePath("dist/JEditorNative.exe"), base);
        QVERIFY(!first.belongsToAnotherCopy() && other.belongsToAnotherCopy());
        QVERIFY(!je::open_with::registerIfNeeded(other, {"md"}, "說明"));
        QVERIFY(first.isEnabled() && !other.isEnabled());
        // 原本的程式搬走或刪掉後，由現在這一份接手 / Once the old copy is moved or deleted, the current one takes over.
        QVERIFY(QFile::remove(installed));
        QVERIFY(je::open_with::registerIfNeeded(other, {"md"}, "說明"));
        QVERIFY(other.isEnabled());
        QCOMPARE(other.extensions(), QStringList("md"));
    }

    void registeredTypesShareTheListWithOtherPrograms() {
        const QString base = QStringLiteral("Software\\JEditorNativeTest-") + QUuid::createUuid().toString();
        const auto cleanup = qScopeGuard([&] { RegDeleteTreeW(HKEY_CURRENT_USER, base.toStdWString().c_str()); });
        const auto exists = [&base](const QString& key) {
            HKEY opened = nullptr;
            const bool found = RegOpenKeyExW(HKEY_CURRENT_USER, (base + key).toStdWString().c_str(), 0, KEY_READ, &opened) == ERROR_SUCCESS;
            RegCloseKey(opened);
            return found;
        };
        const auto text = [&base](const QString& key, const QString& name) {
            wchar_t value[MAX_PATH] = L"";
            DWORD bytes = sizeof(value);
            const auto status = RegGetValueW(HKEY_CURRENT_USER, (base + key).toStdWString().c_str(), name.toStdWString().c_str(), RRF_RT_REG_SZ,
                                             nullptr, value, &bytes);
            return status == ERROR_SUCCESS ? QString::fromWCharArray(value) : QStringLiteral("(missing)");
        };
        const auto other = (base + "\\Classes\\.md\\OpenWithProgids").toStdWString();
        QCOMPARE(RegSetKeyValueW(HKEY_CURRENT_USER, other.c_str(), L"Other.md", REG_SZ, L"", sizeof(wchar_t)), ERROR_SUCCESS);

        const je::FileAssociations old("C:/編輯器 A/JEditorNative.exe", base);
        QVERIFY(!old.isEnabled());
        QVERIFY(old.enable({"html", "md"}, "說明"));
        QVERIFY(old.isEnabled());
        QCOMPARE(old.extensions(), QStringList({"html", "md"}));
        QCOMPARE(text("\\Classes\\JEditorNative.File\\shell\\open\\command", {}), QString("\"C:\\編輯器 A\\JEditorNative.exe\" \"%1\""));
        QCOMPARE(text("\\Classes\\JEditorNative.File\\DefaultIcon", {}), QString("C:\\編輯器 A\\JEditorNative.exe,0"));
        QCOMPARE(text("\\JEditorNative\\Capabilities", "ApplicationIcon"), QString("C:\\編輯器 A\\JEditorNative.exe,0"));
        QCOMPARE(text("\\RegisteredApplications", "JEditor Native"), base + "\\JEditorNative\\Capabilities");
        QCOMPARE(text("\\JEditorNative\\Capabilities", "ApplicationName"), QString("JEditor Native"));
        QCOMPARE(text("\\JEditorNative\\Capabilities\\FileAssociations", ".md"), QString("JEditorNative.File"));
        QCOMPARE(text("\\Classes\\.md\\OpenWithProgids", "JEditorNative.File"), QString());
        // 不碰目前的預設程式 / The current default is left alone.
        QCOMPARE(text("\\Classes\\.md", {}), QString("(missing)"));

        // 換了位置的那一份接手，並移除不再支援的類型 / A copy elsewhere takes over and drops a type that is no longer supported.
        const je::FileAssociations moved("D:/B/JEditorNative.exe", base);
        QVERIFY(moved.enable({"md", "py"}, "說明"));
        QVERIFY(moved.isEnabled() && !old.isEnabled());
        QCOMPARE(moved.extensions(), QStringList({"md", "py"}));
        QVERIFY(!exists("\\Classes\\.html"));
        QVERIFY(old.disable());
        QVERIFY(moved.isEnabled());

        QVERIFY(moved.disable());
        QVERIFY(!moved.isEnabled());
        QVERIFY(!exists("\\Classes\\.py") && !exists("\\Classes\\JEditorNative.File") && !exists("\\JEditorNative"));
        QCOMPARE(text("\\RegisteredApplications", "JEditor Native"), QString("(missing)"));
        QCOMPARE(text("\\Classes\\.md\\OpenWithProgids", "JEditorNative.File"), QString("(missing)"));
        QCOMPARE(text("\\Classes\\.md\\OpenWithProgids", "Other.md"), QString());
    }

    void defaultAppsPageNamesTheProgram() {
        QCOMPARE(je::FileAssociations::defaultAppsPage().toString(QUrl::FullyEncoded),
                 QString("ms-settings:defaultapps?registeredAppUser=JEditor%20Native"));
    }

    void aMovedCopyOwnsItsCommand() {
        const QString base = QStringLiteral("Software\\JEditorNativeTest-") + QUuid::createUuid().toString();
        const auto cleanup = qScopeGuard([&] { RegDeleteTreeW(HKEY_CURRENT_USER, base.toStdWString().c_str()); });
        const je::ExplorerMenu old("C:/A/JEditorNative.exe", base);
        const je::ExplorerMenu moved("D:/B/JEditorNative.exe", base);
        const QString label = QStringLiteral("使用 JEditor Native 開啟");
        QVERIFY(old.setEnabled(true, label));
        QVERIFY(moved.setEnabled(true, label));
        QVERIFY(!old.isEnabled());
        QVERIFY(old.setEnabled(false, label));
        QVERIFY(moved.isEnabled());
        QSettings verb("HKEY_CURRENT_USER\\" + base + "\\JEditorNative", QSettings::NativeFormat);
        verb.setValue("command/.", "other.exe");
        verb.sync();
        QVERIFY(!moved.setEnabled(true, label));
        QVERIFY(moved.setEnabled(false, label));
        QCOMPARE(verb.value("command/.").toString(), QString("other.exe"));
    }
};

QTEST_MAIN(TestExplorerMenu)
#include "test_explorer_menu.moc"
