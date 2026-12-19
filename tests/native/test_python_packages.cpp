#include "core/Packages.h"
#include "core/PythonPackages.h"
#include "ui/BytecodeViewer.h"
#include "ui/PyPiClient.h"
#include "ui/PythonPackagesPanel.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr int kProcessWaitMs = 20000;

// 替身 curl：網址倒數第二段是套件名稱；alpha 與 gamma 有資料，其他回 404
// A stand-in curl: the URL's second-to-last part is the package; alpha and gamma exist, anything else is a 404.
const char* const kFakeCurl =
    "import json, sys\n"
    "name = sys.argv[-1].rstrip('/').split('/')[-2]\n"
    "data = {'alpha': ('Alpha', '1.2', ['1.0', '1.2', '1.1']), 'gamma': ('Gamma', '3.0', ['3.0', '2.5'])}\n"
    "if name not in data:\n"
    "    sys.stderr.write('curl: (22) The requested URL returned error: 404\\n')\n"
    "    sys.exit(22)\n"
    "display, latest, versions = data[name]\n"
    "info = {'name': display, 'version': latest, 'summary': display + ' summary',\n"
    "        'project_urls': {'Homepage': 'https://example.org/' + name}}\n"
    "print(json.dumps({'info': info, 'releases': {v: [{'yanked': False}] for v in versions}}))\n";

// 替身套件管理器：list 印出兩個套件，其他指令只回報收到什麼 / A stand-in package manager: list prints two
// packages, any other command only echoes what it got.
const char* const kFakePip =
    "import json, sys\n"
    "args = sys.argv[1:]\n"
    "if args[0] == 'list':\n"
    "    print(json.dumps([{'name': 'Alpha', 'version': '1.0'}, {'name': 'beta_pkg', 'version': '2.0'}]))\n"
    "else:\n"
    "    print('ran ' + ' '.join(args))\n";

// PyPI 專案 JSON 的縮影：一個撤回的版本、一個沒有檔案的版本、一個不合 PEP 440 的鍵與一個 javascript: 連結
// A miniature PyPI project JSON: one yanked release, one without files, one key that is not PEP 440 and a
// javascript: link.
const char* const kDemoProject =
    "{\"info\": {\"name\": \"Demo_Pkg\", \"version\": \"1.10.0\", \"summary\": \"  A demo\\n package \", "
    "\"home_page\": \"\", \"docs_url\": null, \"requires_python\": \">=3.9\", "
    "\"project_urls\": {\"Homepage\": \"https://demo.example\", \"Documentation\": \"https://docs.example/demo\", "
    "\"Source Code\": \"javascript:alert\", \"Repository\": \"https://git.example/demo\"}}, "
    "\"releases\": {\"1.0\": [{\"yanked\": false}], \"1.10.0\": [{\"yanked\": false}], \"1.2\": [{\"yanked\": true}], "
    "\"2.0rc1\": [{\"yanked\": false}], \"0.9\": [], \"not a version\": [{\"yanked\": false}]}}";

QString testPython() {
    const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
    return QFile::exists(python) ? python : QString();
}

QTreeWidgetItem* findRow(QTreeWidget* list, const QString& name) {
    for (int group = 0; group < list->topLevelItemCount(); ++group) {
        QTreeWidgetItem* parent = list->topLevelItem(group);
        for (int i = 0; i < parent->childCount(); ++i) {
            if (parent->child(i)->text(0) == name) {
                return parent->child(i);
            }
        }
    }
    return nullptr;
}

QString rowText(QTreeWidget* list, const QString& name, int column) {
    const QTreeWidgetItem* item = findRow(list, name);
    return item != nullptr ? item->text(column) : QString();
}

}  // namespace

class TestPythonPackages : public QObject {
    Q_OBJECT

private slots:
    void parsesThePyPiProjectJson() {
        const auto project = je::parsePyPiProject(kDemoProject);
        QVERIFY(project);
        QCOMPARE(project->name, QString("Demo_Pkg"));
        QCOMPARE(project->summary, QString("A demo package"));
        QCOMPARE(project->latest, QString("1.10.0"));
        QCOMPARE(project->requiresPython, QString(">=3.9"));
        QCOMPARE(project->versions, QStringList({"2.0rc1", "1.10.0", "1.0"}));
        QCOMPARE(project->homePage, QString("https://demo.example"));
        QCOMPARE(project->documentation, QString("https://docs.example/demo"));
        // 不是 http(s) 的連結不顯示 / A link that is not http(s) is never shown.
        QCOMPARE(project->source, QString("https://git.example/demo"));
    }

    void rejectsAnythingButAProject() {
        QVERIFY(!je::parsePyPiProject("{}"));
        QVERIFY(!je::parsePyPiProject("[]"));
        QVERIFY(!je::parsePyPiProject("<html>Not Found</html>"));
        QVERIFY(!je::parsePyPiProject("{\"info\": {\"name\": \"\"}}"));
    }

    void ordersVersionsByPep440() {
        QStringList versions{"1.0", "1.0a1", "1.0.post1", "1.10", "1.0b1", "1.0rc1", "1.0.dev0", "2!0.1",
                             "1.1", "1.0a1.dev1", "1.0.post1.dev1", "1.0a2", "1.0+local", "banana"};
        je::sortVersionsDescending(versions);
        QCOMPARE(versions, QStringList({"2!0.1", "1.10", "1.1", "1.0.post1", "1.0.post1.dev1", "1.0+local", "1.0", "1.0rc1",
                                        "1.0b1", "1.0a2", "1.0a1", "1.0a1.dev1", "1.0.dev0", "banana"}));
        QCOMPARE(je::comparePythonVersions("1.0", "1.0.0"), 0);
        QCOMPARE(je::comparePythonVersions("v1.0-1", "1.0.post1"), 0);
        QVERIFY(je::comparePythonVersions("1.0+abc.5", "1.0+abc.10") < 0);
        QVERIFY(je::comparePythonVersions("1.0+5", "1.0+abc") > 0);
        QVERIFY(je::isPreReleaseVersion("1.0rc1"));
        QVERIFY(je::isPreReleaseVersion("1.0.dev3"));
        QVERIFY(!je::isPreReleaseVersion("1.0.post1"));
        QVERIFY(je::hasNewerVersion("1.0", "1.2"));
        QVERIFY(!je::hasNewerVersion("2.0", "1.2"));
        QVERIFY(!je::hasNewerVersion("", "1.2"));
        QVERIFY(!je::hasNewerVersion("1.0", ""));
    }

    void namesAndUrlsAreSafe() {
        QCOMPARE(je::normalizedPackageName("Foo__Bar.-baz"), QString("foo-bar-baz"));
        QVERIFY(je::isValidPackageName("requests"));
        QVERIFY(je::isValidPackageName("a"));
        QVERIFY(je::isValidPackageName("zope.interface"));
        for (const char* bad : {"", "-a", "a b", "x/../y", "a;b", "a?b=c", "a@https"}) {
            QVERIFY2(!je::isValidPackageName(bad), bad);
        }
        QCOMPARE(je::pypiProjectUrl("Django_REST"), QString("https://pypi.org/pypi/django-rest/json"));
        QVERIFY(je::pypiProjectUrl("a/b").isEmpty());
        const QStringList arguments = je::pypiCurlArguments("requests");
        QCOMPARE(arguments.last(), QString("https://pypi.org/pypi/requests/json"));
        for (const char* flag : {"--fail", "--proto", "=https", "--max-time", "--max-filesize", "--connect-timeout"}) {
            QVERIFY2(arguments.contains(QString(flag)), flag);
        }
        QVERIFY(je::pypiCurlArguments("../etc").isEmpty());
    }

    void buildsPackageCommands() {
        QCOMPARE(je::packageInstallArguments("requests"), QStringList({"install", "requests"}));
        QCOMPARE(je::packageInstallArguments("requests", "2.31.0"), QStringList({"install", "requests==2.31.0"}));
        // 不是版本的字串不會變成需求的一部分 / Text that is not a version never becomes part of the requirement.
        QCOMPARE(je::packageInstallArguments("requests", "1 @ https://x"), QStringList({"install", "requests"}));
        QCOMPARE(je::packageUninstallArguments("requests"), QStringList({"uninstall", "-y", "requests"}));
        const QStringList install = je::packageInstallArguments("numpy", "2.1.0");
        QCOMPARE(je::packageCommandFor(je::PackageTool::Pip, "py", install, false, "uv"),
                 QStringList({"py", "-m", "pip", "install", "numpy==2.1.0"}));
        QCOMPARE(je::packageCommandFor(je::PackageTool::Uv, "py", install, true, "uv"),
                 QStringList({"uv", "pip", "install", "--python", "py", "numpy==2.1.0"}));
        const QStringList bytecode = je::bytecodeCommand("py", "C:/p/m.py");
        QCOMPARE(bytecode.mid(0, 5), QStringList({"py", "-I", "-X", "utf8", "-c"}));
        QCOMPARE(bytecode.last(), QString("C:/p/m.py"));
    }

    void filtersAndParsesInstalledPackages() {
        const QList<je::PackageInfo> packages =
            je::parsePackageList("WARNING: pip is old\n[{\"name\": \"requests\", \"version\": \"2.0\"},"
                                 " {\"name\": \"Alpha_Beta\", \"version\": \"1\"}, {\"name\": \"PyYAML\", \"version\": \"6\"}]");
        QCOMPARE(packages.size(), 3);
        QCOMPARE(packages.first().name, QString("Alpha_Beta"));
        QCOMPARE(je::filterInstalledPackages(packages, "alpha-b").size(), 1);
        QCOMPARE(je::filterInstalledPackages(packages, "YAML").first().name, QString("PyYAML"));
        QCOMPARE(je::filterInstalledPackages(packages, "  ").size(), 3);
        QVERIFY(je::filterInstalledPackages(packages, "zzz").isEmpty());
    }

    void panelListsChecksSearchesAndInstalls() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir root;
        je::PyPiClient::clearSessionCache();
        je::PythonPackagesPanel panel([python] { return python; }, root.path(), {python, "-c", kFakeCurl});
        panel.setCommandBuilder([python](const QString&, const QStringList& arguments) {
            return QStringList{python, "-c", kFakePip} + arguments;
        });
        auto* list = panel.findChild<QTreeWidget*>("packageList");
        auto* log = panel.findChild<QPlainTextEdit*>("packageLog");
        auto* status = panel.findChild<QLabel*>("packageStatus");
        panel.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItem(0)->childCount(), 2, kProcessWaitMs);
        QCOMPARE(rowText(list, "beta_pkg", 1), QString("2.0"));
        panel.checkForUpdates();
        QTRY_COMPARE_WITH_TIMEOUT(rowText(list, "Alpha", 2), QString("1.2"), kProcessWaitMs);
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("1 updates available"), kProcessWaitMs);
        QVERIFY(findRow(list, "Alpha")->font(2).bold());
        list->setCurrentItem(findRow(list, "Alpha"));
        auto* versions = panel.findChild<QComboBox*>("packageVersions");
        QCOMPARE(versions->count(), 3);
        QCOMPARE(versions->currentText(), QString("1.2"));
        auto* upgrade = panel.findChild<QPushButton*>("upgradePackage");
        QVERIFY(upgrade->isEnabled());
        upgrade->click();
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText().contains("ran install Alpha==1.2"), kProcessWaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText().contains("Done."), kProcessWaitMs);
        panel.findChild<QLineEdit*>("packageSearch")->setText("gamma");
        QTRY_VERIFY_WITH_TIMEOUT(findRow(list, "Gamma") != nullptr, kProcessWaitMs);
        QCOMPARE(list->topLevelItem(0)->childCount(), 0);
        list->setCurrentItem(findRow(list, "Gamma"));
        auto* install = panel.findChild<QPushButton*>("installPackage");
        QTRY_VERIFY_WITH_TIMEOUT(install->isEnabled(), kProcessWaitMs);
        install->click();
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText().contains("ran install Gamma==3.0"), kProcessWaitMs);
        panel.findChild<QLineEdit*>("packageSearch")->setText("nothing-here");
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItem(1)->childCount() == 1
                                     && list->topLevelItem(1)->child(0)->text(0).contains("No package named"),
                                 kProcessWaitMs);
    }

    void bytecodeViewerDisassemblesEditorText() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        // 目前目錄裡有個同名的 dis.py：隔離模式下不會被載入 / A dis.py in the current directory is never imported
        // in isolated mode.
        QTemporaryDir directory;
        QFile planted(QDir(directory.path()).filePath("dis.py"));
        QVERIFY(planted.open(QIODevice::WriteOnly));
        planted.write("raise SystemExit('hijacked')\n");
        planted.close();
        const QString previous = QDir::currentPath();
        QDir::setCurrent(directory.path());
        QString source = "def f(x):\n    return x + 1\n";
        je::BytecodeViewer viewer([python] { return python; }, [&source] { return je::BytecodeSource{"m.py", source}; }, QFont());
        auto* output = viewer.findChild<QPlainTextEdit*>("bytecodeOutput");
        auto* status = viewer.findChild<QLabel*>("bytecodeStatus");
        viewer.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("Disassembly of <code object f"), kProcessWaitMs);
        QVERIFY(!output->toPlainText().contains("hijacked"));
        source = "def broken(:\n";
        viewer.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("SyntaxError"), kProcessWaitMs);
        QTRY_VERIFY(status->text().contains("1"));
        QDir::setCurrent(previous);
    }
};

QTEST_MAIN(TestPythonPackages)
#include "test_python_packages.moc"
