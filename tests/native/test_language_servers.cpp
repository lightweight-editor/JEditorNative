#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/ProjectRoot.h"
#include "core/Settings.h"

#include <QDir>
#include <QSet>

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
