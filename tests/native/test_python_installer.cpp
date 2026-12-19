#include "core/PythonInstaller.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

namespace {

const char kUvDownloads[] = R"j([
  {"key": "cpython-3.15.0a8-windows-x86_64-none", "version": "3.15.0a8", "version_parts": {"major": 3, "minor": 15, "patch": 0},
   "path": null, "os": "windows", "variant": "default", "implementation": "cpython", "arch": "x86_64"},
  {"key": "cpython-3.14.4-windows-x86_64-none", "version": "3.14.4", "version_parts": {"major": 3, "minor": 14, "patch": 4},
   "path": null, "os": "windows", "variant": "default", "implementation": "cpython", "arch": "x86_64"},
  {"key": "cpython-3.14.3-windows-x86_64-none", "version": "3.14.3", "version_parts": {"major": 3, "minor": 14, "patch": 3},
   "path": null, "os": "windows", "variant": "default", "implementation": "cpython", "arch": "x86_64"},
  {"key": "cpython-3.14.4+freethreaded", "version": "3.14.4", "version_parts": {"major": 3, "minor": 14, "patch": 4},
   "path": null, "os": "windows", "variant": "freethreaded", "implementation": "cpython", "arch": "x86_64"},
  {"key": "cpython-3.12.13-windows", "version": "3.12.13", "version_parts": {"major": 3, "minor": 12, "patch": 13},
   "path": null, "os": "windows", "variant": "default", "implementation": "cpython", "arch": "x86_64"},
  {"key": "cpython-3.9.25-windows", "version": "3.9.25", "version_parts": {"major": 3, "minor": 9, "patch": 25},
   "path": null, "os": "windows", "variant": "default", "implementation": "cpython", "arch": "x86_64"},
  {"key": "pypy-3.11.13", "version": "3.11.13", "version_parts": {"major": 3, "minor": 11, "patch": 13},
   "path": null, "os": "windows", "variant": "default", "implementation": "pypy", "arch": "x86_64"}
])j";

const char kUvInstalled[] = R"j([
  {"version": "3.14.4", "path": "C:\\Users\\me\\AppData\\Roaming\\uv\\python\\cpython-3.14.4\\python.exe", "implementation": "cpython"},
  {"version": "3.13.1", "path": null, "implementation": "cpython"},
  {"version": "3.11.13", "path": "C:\\pypy\\python.exe", "implementation": "pypy"}
])j";

}  // namespace

class TestPythonInstaller : public QObject {
    Q_OBJECT

private slots:
    void thePinnedTableCoversTheSupportedVersions() {
        const QList<je::PythonRelease>& releases = je::pinnedPythonReleases();
        QCOMPARE(releases.size(), 5);
        for (int minor = 10; minor <= 14; ++minor) {
            const je::PythonRelease* release = je::pinnedRelease(minor);
            QVERIFY(release != nullptr);
            QVERIFY(release->url.startsWith(QStringLiteral("https://www.python.org/ftp/python/") + release->version + u'/'));
            QVERIFY(release->url.endsWith(QStringLiteral("-amd64.exe")));
            QCOMPARE(release->sha256.size(), 64);
            QVERIFY(release->size > 0);
        }
        QVERIFY(je::pinnedRelease(9) == nullptr);
        const QList<je::OfferedPython> offered = je::defaultOfferedPythons();
        QCOMPARE(offered.first(), (je::OfferedPython{"3.14", 14, true}));
        QVERIFY(!offered.last().recommended);
    }

    void uvDownloadsKeepTheNewestStableCPythonPerMinor() {
        const QList<je::OfferedPython> offered = je::parseUvDownloads(kUvDownloads);
        QCOMPARE(offered, (QList<je::OfferedPython>{{"3.14.4", 14, true}, {"3.12.13", 12, false}}));
        QVERIFY(je::parseUvDownloads("not json").isEmpty());
    }

    void uvInstalledListsCPythonWithAPath() {
        const QList<je::InstalledPython> installed = je::parseUvInstalled(kUvInstalled);
        QCOMPARE(installed.size(), 1);
        QCOMPARE(installed[0].version, QString("3.14.4"));
#ifdef Q_OS_WIN
        QCOMPARE(installed[0].path, QString("C:/Users/me/AppData/Roaming/uv/python/cpython-3.14.4/python.exe"));
#else
        // Linux 的反斜線是檔名字元，不是分隔符號；那裡的 uv 本來就給 / 分隔的路徑
        // On Linux a backslash is a file name character, not a separator; uv there prints /-separated paths.
        QCOMPARE(installed[0].path, QString(R"(C:\Users\me\AppData\Roaming\uv\python\cpython-3.14.4\python.exe)"));
        const QList<je::InstalledPython> posix = je::parseUvInstalled(
            R"([{"version": "3.13.1", "path": "/home/me/.local/share/uv/python/cpython-3.13.1/bin/python3.13", "implementation": "cpython"}])");
        QCOMPARE(posix.size(), 1);
        QCOMPARE(posix[0].path, QString("/home/me/.local/share/uv/python/cpython-3.13.1/bin/python3.13"));
#endif
    }

    void strategiesFollowTheToolsThatExist() {
        using je::InstallStrategy;
        const je::InstallTools all{"uv.exe", "winget.exe", "curl.exe"};
        QCOMPARE(je::availableStrategies(all, 14),
                 (QList<InstallStrategy>{InstallStrategy::Uv, InstallStrategy::Winget, InstallStrategy::PythonOrg}));
        QCOMPARE(je::availableStrategies({"", "winget.exe", "curl.exe"}, 12),
                 (QList<InstallStrategy>{InstallStrategy::Winget, InstallStrategy::PythonOrg}));
        // python.org 只用於釘住了 SHA-256 的版本 / python.org only for versions with a pinned SHA-256.
        QCOMPARE(je::availableStrategies({"", "", "curl.exe"}, 9), QList<InstallStrategy>{});
        QVERIFY(je::availableStrategies({}, 14).isEmpty());
    }

    void commandsAreArgumentListsWithSafeOptions() {
        QCOMPARE(je::uvInstallCommand("uv", "3.13"), (QStringList{"uv", "python", "install", "3.13"}));
        const QStringList winget = je::wingetInstallCommand("winget", 12);
        QVERIFY(winget.contains("Python.Python.3.12"));
        QVERIFY(winget.contains("user"));
        const QStringList curl = je::curlDownloadCommand("curl.exe", *je::pinnedRelease(14), "C:/t/py.exe");
        QCOMPARE(curl.at(curl.indexOf("--proto") + 1), QString("=https"));
        QVERIFY(curl.contains("--fail"));
        QCOMPARE(curl.last(), je::pinnedRelease(14)->url);
        const QStringList install = je::pythonOrgInstallCommand("C:/t/py.exe");
        QVERIFY(install.contains("InstallAllUsers=0"));
        QVERIFY(install.contains("PrependPath=0"));
    }

    void aDownloadIsCheckedAgainstItsDigestAndSize() {
        QTemporaryDir dir;
        const QString path = dir.filePath("installer.exe");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("abc");
        file.close();
        // "abc" 的 SHA-256 是公開的測試向量 / The SHA-256 of "abc" is a published test vector.
        const QString abc = QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        QCOMPARE(je::fileSha256(path), abc);
        QString error;
        QVERIFY(je::verifyDownload(path, {"x", 14, "https://example", abc, 3}, &error));
        QVERIFY(!je::verifyDownload(path, {"x", 14, "https://example", abc, 4}, &error));
        QVERIFY(error.contains("size"));
        QVERIFY(!je::verifyDownload(path, {"x", 14, "https://example", QString(64, u'0'), 3}, &error));
        QVERIFY(error.contains("SHA-256"));
        QVERIFY(!je::verifyDownload(dir.filePath("missing.exe"), {"x", 14, "", abc, 3}, &error));
    }

    void installFoldersAndVersionTextAreRead() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("Python312");
        QDir(dir.path()).mkpath("Python314");
        QDir(dir.path()).mkpath("Python313");  // 沒有 python.exe / No python.exe.
        for (const char* folder : {"Python312", "Python314"}) {
            QFile exe(dir.filePath(QStringLiteral("%1/python.exe").arg(folder)));
            QVERIFY(exe.open(QIODevice::WriteOnly));
        }
        const QStringList found = je::pythonOrgInstalls(dir.path());
        QCOMPARE(found.size(), 2);
        QVERIFY(found.first().endsWith("Python314/python.exe"));
        QCOMPARE(je::pythonMinorFromVersionText("Python 3.12.4\r\n"), 12);
        QCOMPARE(je::pythonMinorFromVersionText("nothing"), 0);
        QProcessEnvironment environment;
#ifdef Q_OS_WIN
        const QString root = QStringLiteral("C:");
#else
        const QString root;
#endif
        environment.insert("PATH", QStringList{root + "/tools", root + "/bin"}.join(QDir::listSeparator()));
        environment.insert("USERPROFILE", root + "/Users/me");
        const QStringList uv = je::uvCandidates(environment, root + "/project");
        QVERIFY(uv.contains(root + "/Users/me/.local/bin/uv.exe") || uv.contains(root + "/Users/me/.local/bin/uv"));
        QVERIFY(uv.first().startsWith(root + "/tools/"));
    }

    void realUvListsDownloadableVersions() {
        QString uv;
        for (const QString& candidate : je::uvCandidates(QProcessEnvironment::systemEnvironment(), QString())) {
            if (QFileInfo(candidate).isFile()) {
                uv = candidate;
                break;
            }
        }
        if (uv.isEmpty()) {
            QSKIP("uv is not installed");
        }
        // 只列出可下載的版本，不安裝任何東西 / Only lists the downloadable versions; nothing is installed.
        QProcess process;
        process.start(uv, {"python", "list", "--only-downloads", "--output-format", "json"});
        QVERIFY(process.waitForFinished(120000));
        QCOMPARE(process.exitCode(), 0);
        const QList<je::OfferedPython> offered = je::parseUvDownloads(process.readAllStandardOutput());
        QVERIFY(!offered.isEmpty());
        QVERIFY(offered.first().recommended);
        QVERIFY(offered.first().minor >= 13);
    }
};

QTEST_GUILESS_MAIN(TestPythonInstaller)
#include "test_python_installer.moc"
