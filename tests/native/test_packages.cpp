#include "core/Packages.h"

#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

class TestPackages : public QObject {
    Q_OBJECT

private slots:
    void packageListsAreParsedAndSorted() {
        const auto packages = je::parsePackageList("WARNING: old pip\n[{\"name\": \"requests\", \"version\": \"2.32\"}, "
                                                   "{\"name\": \"Black\", \"version\": \"25.1\"}]");
        QCOMPARE(packages.size(), 2);
        QCOMPARE(packages[0], (je::PackageInfo{"Black", "25.1"}));
        QVERIFY(je::parsePackageList("nothing").isEmpty());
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
