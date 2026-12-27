#include "core/Packages.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class TestPackages : public QObject {
    Q_OBJECT

private slots:
    void rebuildingTheSameEnvironmentInvalidatesAnEarlierListing() {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        QVERIFY(QDir(project.path()).mkpath(".venv/bin"));
        const QString python = project.filePath(".venv/bin/python");
        QVERIFY(!je::packageEnvironment({}).isValid());
        QVERIFY(!je::packageEnvironment(python).isValid());
        QFile executable(python);
        QVERIFY(executable.open(QIODevice::WriteOnly));
        executable.close();
        const auto original = je::packageEnvironment(python);
        QVERIFY(original.isValid());
        QCOMPARE(original.python, python);
        QVERIFY(je::packageEnvironment(python) == original);
        QFile config(project.filePath(".venv/pyvenv.cfg"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.close();
        const auto configured = je::packageEnvironment(python);
        QVERIFY(configured != original);
        QVERIFY(config.open(QIODevice::Append));
        QCOMPARE(config.write("home = other"), 12);
        config.close();
        const auto changed = je::packageEnvironment(python);
        QVERIFY(changed != configured);
        QVERIFY(executable.open(QIODevice::Append));
        QCOMPARE(executable.write("replacement"), 11);
        executable.close();
        QVERIFY(je::packageEnvironment(python) != changed);
    }

    void packageListsAreParsedAndSorted() {
        const auto packages = je::parsePackageList("WARNING: old pip\n[{\"name\": \"requests\", \"version\": \"2.32\"}, "
                                                   "{\"name\": \"Black\", \"version\": \"25.1\"}]");
        QCOMPARE(packages.size(), 2);
        QCOMPARE(packages[0], (je::PackageInfo{"Black", "25.1"}));
        bool ok = false;
        QVERIFY(je::parsePackageList("[notice] new version\n[]", &ok).isEmpty());
        QVERIFY(ok);
        QVERIFY(je::parsePackageList("nothing", &ok).isEmpty());
        QVERIFY(!ok);
        QVERIFY(je::parsePackageList(R"([{"name":"valid","version":"1"},{}])", &ok).isEmpty());
        QVERIFY(!ok);
        QVERIFY(je::parsePackageList(R"([{"name":"--flag","version":"1"}])", &ok).isEmpty());
        QVERIFY(!ok);
    }

    void uvIsUsedOnlyWithoutPip() {
        QCOMPARE(je::packageCommand("py", {"install", "x"}, true, "uv"), (QStringList{"py", "-m", "pip", "install", "x"}));
        QCOMPARE(je::packageCommand("py", {"install", "x"}, false, "uv"),
                 (QStringList{"uv", "pip", "install", "--python", "py", "x"}));
        QCOMPARE(je::packageCommand("py", {"list"}, false, ""), (QStringList{"py", "-m", "pip", "list"}));
    }

    void pipIsFoundInAVirtualEnvironment() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("Scripts");
        const QString python = dir.filePath("Scripts/python.exe");
        QVERIFY(!je::interpreterHasPip(python));
        QDir(dir.path()).mkpath("Lib/site-packages/pip");
        QVERIFY(je::interpreterHasPip(python));
    }

    void pyLauncherOutputGivesPaths() {
        const QString output = " -V:3.14 *        C:\\Python314\\python.exe\r\n -V:3.12          D:\\Tools\\Py 3.12\\python.exe\r\n";
        QCOMPARE(je::parsePyLauncherList(output), (QStringList{"C:/Python314/python.exe", "D:/Tools/Py 3.12/python.exe"}));
    }
};

QTEST_GUILESS_MAIN(TestPackages)
#include "test_packages.moc"
