#include "core/EnvironmentOverrides.h"

#include <QProcessEnvironment>
#include <QtTest>

class TestEnvironmentOverrides : public QObject {
    Q_OBJECT

private slots:
    void init() {
        for (const char* name : {"JE_TEST_SET", "JE_TEST_UNSET", "QT_PLUGIN_PATH", "JE_TEST_LAUNCHER_UNSET",
                                 je::kLauncherOverrides, "JEDITOR_ORIGINAL_QT_PLUGIN_PATH",
                                 "JEDITOR_ORIGINAL_JE_TEST_LAUNCHER_UNSET"}) {
            qunsetenv(name);
        }
    }

    void childProcessesSeeTheUsersOwnValuesAfterRestore() {
        qputenv("JE_TEST_SET", "user value");
        je::EnvironmentOverrides overrides;
        overrides.set("JE_TEST_SET", "editor value");
        overrides.set("JE_TEST_UNSET", "editor only");
        overrides.set("JE_TEST_SET", "second editor value");
        QCOMPARE(qgetenv("JE_TEST_SET"), QByteArray("second editor value"));
        QCOMPARE(qgetenv("JE_TEST_UNSET"), QByteArray("editor only"));

        overrides.restore();
        const QProcessEnvironment child = QProcessEnvironment::systemEnvironment();
        QCOMPARE(child.value(QStringLiteral("JE_TEST_SET")), QStringLiteral("user value"));
        QVERIFY(!child.contains(QStringLiteral("JE_TEST_UNSET")));
    }

    void theLauncherPluginPathGivesWayToTheUsersAndLeavesNoTrace() {
        // 啟動層把 QT_PLUGIN_PATH 指向編輯器的外掛，並記下使用者原本的 PySide6 路徑
        // The launch layer points QT_PLUGIN_PATH at the editor's plugins and records the user's PySide6 path.
        qputenv("QT_PLUGIN_PATH", "C:/JEditorNative/jeditor_native/qt_plugins");
        qputenv("JEDITOR_ORIGINAL_QT_PLUGIN_PATH", "C:/PySide6/plugins");
        qputenv("JE_TEST_LAUNCHER_UNSET", "launcher only");
        qputenv(je::kLauncherOverrides, "QT_PLUGIN_PATH;JE_TEST_LAUNCHER_UNSET;");
        je::EnvironmentOverrides overrides;
        overrides.adoptLauncherOverrides();
        QCOMPARE(qgetenv("QT_PLUGIN_PATH"), QByteArray("C:/JEditorNative/jeditor_native/qt_plugins"));
        QVERIFY(!qEnvironmentVariableIsSet(je::kLauncherOverrides));
        QVERIFY(!qEnvironmentVariableIsSet("JEDITOR_ORIGINAL_QT_PLUGIN_PATH"));

        overrides.restore();
        QCOMPARE(qgetenv("QT_PLUGIN_PATH"), QByteArray("C:/PySide6/plugins"));
        QVERIFY(!qEnvironmentVariableIsSet("JE_TEST_LAUNCHER_UNSET"));
    }

    void withoutTheLauncherNothingChanges() {
        qputenv("QT_PLUGIN_PATH", "C:/PySide6/plugins");
        je::EnvironmentOverrides overrides;
        overrides.adoptLauncherOverrides();
        overrides.restore();
        QCOMPARE(qgetenv("QT_PLUGIN_PATH"), QByteArray("C:/PySide6/plugins"));
    }
};

QTEST_GUILESS_MAIN(TestEnvironmentOverrides)
#include "test_environment_overrides.moc"
