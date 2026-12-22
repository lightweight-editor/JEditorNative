#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/ProjectRoot.h"
#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>

#include <QtTest>

class TestLanguageServers : public QObject {
    Q_OBJECT

private slots:
    void suffixesMapToLanguageIds() {
        QCOMPARE(je::languageIdForPath("pkg/mod.py"), QString("python"));
        QCOMPARE(je::languageIdForPath("STUB.PYI"), QString("python"));
        QCOMPARE(je::languageIdForPath("main.rs"), QString("rust"));
        QVERIFY(je::languageIdForPath("README").isEmpty());
    }

    void documentServersHaveExternalFallbacks() {
        for (const auto& id : {QString("json"), QString("jsonc")}) {
            QCOMPARE(je::defaultServerCandidates(id).value(0), (QStringList{"vscode-json-language-server", "--stdio"}));
        }
        QCOMPARE(je::defaultServerCandidates("markdown").value(0), (QStringList{"marksman", "server"}));
        QVERIFY(je::defaultServerCandidates("rust").isEmpty());
    }

    void theFirstServerThatCanBeFoundIsChosen() {
        const QList<QStringList> candidates = je::defaultServerCandidates("python");
        QVERIFY(candidates.size() >= 2);
        const je::ProgramFinder onlyPylsp = [](const QString& program) {
            return program == "pylsp" ? QStringLiteral("C:/env/Scripts/pylsp.exe") : QString();
        };
        QCOMPARE(je::resolveServerCommand(candidates, onlyPylsp), QStringList{"C:/env/Scripts/pylsp.exe"});
    }

    void argumentsAreKeptAndNothingFoundGivesAnEmptyCommand() {
        const je::ProgramFinder everything = [](const QString& program) { return QStringLiteral("/bin/") + program; };
        const QStringList command = je::resolveServerCommand(je::defaultServerCandidates("python"), everything);
        QCOMPARE(command.value(1), QString("--stdio"));
        const je::ProgramFinder nothing = [](const QString&) { return QString(); };
        QVERIFY(je::resolveServerCommand(je::defaultServerCandidates("python"), nothing).isEmpty());
        QVERIFY(je::defaultServerCandidates("cobol").isEmpty());
    }

    void theProjectVirtualEnvironmentComesBeforePath() {
        const QString root = QStringLiteral("D:/project");
        const QStringList dirs = je::virtualEnvBinDirs(root);
        QVERIFY(dirs.first().startsWith(root + "/.venv"));
        const je::FileExists venvOnly = [&dirs](const QString& path) { return path.startsWith(dirs.first()); };
        const QString found = je::findPythonInterpreter(root, venvOnly, {"C:/Python/python.exe"});
        QVERIFY(found.startsWith(dirs.first()));
        const je::FileExists none = [](const QString&) { return false; };
        QCOMPARE(je::findPythonInterpreter(root, none, {QString(), "C:/Python/python.exe"}), QString("C:/Python/python.exe"));
    }

    void onlyARealEnvironmentCountsAsOne() {
        QTemporaryDir files;
        const auto create = [&files](const QString& name) {
            const QString path = files.filePath(name);
            QFile file(path);
            return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) ? path : QString();
        };
        const QString venv = create("venv/Scripts/python.exe");
        const QString conda = create("conda/python.exe");
        const QString installed = create("usr/bin/python3");
        // Microsoft Store 的捷徑與 pyenv 的轉接程式：旁邊沒有環境 / The Store alias and a pyenv shim: no environment around them.
        const QString alias = create("shims/python.exe");
        QVERIFY(!je::isPythonEnvironment(venv));
        create("venv/pyvenv.cfg");
        QVERIFY(QDir().mkpath(files.filePath("conda/Lib/site-packages")));
        QVERIFY(QDir().mkpath(files.filePath("usr/lib/python3.12")));
        QVERIFY(je::isPythonEnvironment(venv));
        QVERIFY(je::isPythonEnvironment(conda));
        QVERIFY(je::isPythonEnvironment(installed));
        QVERIFY(!je::isPythonEnvironment(alias));
        QVERIFY(!je::isPythonEnvironment(files.filePath("venv/Scripts/missing.exe")));
        QVERIFY(!je::isPythonEnvironment("python"));
        QVERIFY(!je::isPythonEnvironment(QString()));
    }

    void theInterpreterIsSharedWithPythonServers() {
        QVERIFY(je::pythonServerConfiguration(QString()).isEmpty());
        const QJsonObject sections = je::pythonServerConfiguration("C:/env/python.exe");
        QCOMPARE(sections["python"]["pythonPath"].toString(), QString("C:/env/python.exe"));
        QCOMPARE(sections["ty"]["pythonExtension"]["activeEnvironment"]["executable"]["sysPrefix"].toString(),
                 QString("C:/env/python.exe"));
    }

    void aTerminalEnvironmentActivatesTheProjectVirtualEnvironment() {
        const QString root = QStringLiteral("D:/project");
        QProcessEnvironment base;
        base.insert("PATH", "C:/Windows");
        base.insert("PYTHONHOME", "C:/Python");
        const QString bin = je::virtualEnvBinDirs(root).first();
        const je::FileExists venv = [&bin](const QString& path) { return path.startsWith(bin); };
        const QProcessEnvironment activated = je::activatedEnvironment(base, root, venv);
        QCOMPARE(activated.value("PATH"), QDir::toNativeSeparators(bin) + QDir::listSeparator() + "C:/Windows");
        QCOMPARE(activated.value("VIRTUAL_ENV"), QDir::toNativeSeparators(root + "/.venv"));
        QVERIFY(!activated.contains("PYTHONHOME"));
        const je::FileExists none = [](const QString&) { return false; };
        QCOMPARE(je::activatedEnvironment(base, root, none), base);
    }

    void missingToolFoldersGoFirstAndPresentOnesKeepTheirPlace() {
        const QChar separator = QDir::listSeparator();
        const auto path = [separator](const QStringList& folders) { return folders.join(separator); };
        // Finder 啟動時的 PATH / The PATH of a launch from the Finder.
        const QString finder = path({"/usr/bin", "/bin", "/usr/sbin", "/sbin"});
        const QStringList tools{"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/opt/homebrew/bin"};
        QCOMPARE(je::withSearchFolders(finder, tools),
                 path({"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/bin", "/usr/sbin", "/sbin"}));
        // 終端機的 PATH 已經有它們，順序不變 / A terminal's PATH already has them and keeps its order.
        const QString terminal = path({"/Users/me/.pyenv/shims", "/usr/local/bin", "/usr/bin", "/opt/homebrew/bin"});
        QCOMPARE(je::withSearchFolders(terminal, tools), terminal);
        QCOMPARE(je::withSearchFolders(QString(), {"/opt/homebrew/bin"}), QString("/opt/homebrew/bin"));
        QCOMPARE(je::withSearchFolders(finder, {}), finder);
#ifdef Q_OS_MACOS
        for (const QString& folder : je::loginToolFolders()) {
            QVERIFY2(QDir::isAbsolutePath(folder) && QFileInfo(folder).isDir(), qPrintable(folder));
        }
#else
        QVERIFY(je::loginToolFolders().isEmpty());
#endif
    }

    void theProjectRootIsTheNearestFolderWithAMarker() {
        // 絕對路徑在 Windows 有磁碟機代號，在 Linux 只從 / 開始
        // Absolute paths carry a drive letter on Windows and start at / elsewhere.
#ifdef Q_OS_WIN
        const QString drive = QStringLiteral("D:");
#else
        const QString drive;
#endif
        const QSet<QString> present = {drive + "/work/app/.git", drive + "/work/app/pkg/sub/setup.py"};
        const je::FileExists exists = [&present](const QString& path) { return present.contains(path); };
        QCOMPARE(je::findProjectRoot(drive + "/work/app/pkg/mod", exists), drive + "/work/app");
        QCOMPARE(je::findProjectRoot(drive + "/work/app/pkg/sub/deeper", exists), drive + "/work/app/pkg/sub");
        // 沒有任何標記時用起點本身 / With no marker anywhere, the start folder itself.
        QCOMPARE(je::findProjectRoot(drive + "/elsewhere/x", exists), drive + "/elsewhere/x");
    }

    void aServerOverrideIsSplitByQuotingRules() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "JEditorNativeTest", "override");
        settings.setValue("lsp/python", R"("C:/Program Files/srv/server.exe" --stdio)");
        QCOMPARE(je::serverOverride(settings, "python"), (QStringList{"C:/Program Files/srv/server.exe", "--stdio"}));
        QVERIFY(je::serverOverride(settings, "rust").isEmpty());
        settings.clear();
    }

    void recentListsMoveTheNewestToTheFrontAndStayBounded() {
        QStringList recent = {"a", "b", "c"};
        recent = je::pushRecent(recent, "c", 3);
        QCOMPARE(recent, (QStringList{"c", "a", "b"}));
        recent = je::pushRecent(recent, "d", 3);
        QCOMPARE(recent, (QStringList{"d", "c", "a"}));
    }
};

QTEST_APPLESS_MAIN(TestLanguageServers)
#include "test_language_servers.moc"
