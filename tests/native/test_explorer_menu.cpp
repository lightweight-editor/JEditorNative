#include "core/LaunchRequest.h"
#include "ui/ExplorerMenu.h"
#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QProcess>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>
#include <qt_windows.h>

class TestExplorerMenu : public QObject {
    Q_OBJECT

private slots:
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
        child.start(path, {"isolatedSettings"});
        QVERIFY(child.waitForFinished());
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
        // 子行程的 HKCU 只指向這個測試專用的機碼。
        // Redirect HKCU only in the child process so the real Explorer menu stays untouched.
        const auto root = (QStringLiteral("Software\\JEditorNativeTest-") + QUuid::createUuid().toString()).toStdWString();
        HKEY key = nullptr;
        QCOMPARE(RegCreateKeyExW(HKEY_CURRENT_USER, root.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr), ERROR_SUCCESS);
        const auto cleanup = qScopeGuard([&] {
            RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
            RegCloseKey(key);
            RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
        });
        QCOMPARE(RegOverridePredefKey(HKEY_CURRENT_USER, key), ERROR_SUCCESS);
        const je::ExplorerMenu menu(exe);
        je::GeneralSettingsPage page;
        auto* box = page.findChild<QCheckBox*>("explorerMenu");
        QVERIFY(box && !box->isChecked());
        box->click();
        QVERIFY(!menu.isEnabled());
        page.apply();
        QVERIFY(menu.isEnabled());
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
        QCOMPARE(RegGetValueW(key, L"Software\\Classes\\*\\shell\\JEditorNative", nullptr, RRF_RT_REG_SZ, nullptr, nullptr, nullptr), ERROR_FILE_NOT_FOUND);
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
