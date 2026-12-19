#include "core/PluginCommands.h"
#include "core/PluginRegistry.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QSet>
#include <QtTest>

namespace {

QJsonArray array(const char* json) {
    return QJsonDocument::fromJson(json).array();
}

je::PathExists existsIn(const QSet<QString>& files) {
    return [files](const QString& path) { return files.contains(QDir::cleanPath(path)); };
}

}  // namespace

class TestPluginCommands : public QObject {
    Q_OBJECT

private slots:
    void manifestsOfBothVersionsParseAndBadEntriesAreSkipped() {
        const QByteArray json = R"j({"id": "docker", "formatVersion": 2,
            "commands": [{"id": "up", "title": "Compose Up", "menu": "Tools/Docker", "command": ["docker", "compose", "up", "-d"],
                          "output": "run", "when": {"projectFiles": ["compose.yaml"]}, "env": {"A": "${input:Tag}"}},
                         {"id": "bad", "title": "No command"},
                         {"id": "weird", "title": "Odd", "command": ["x"], "output": "printer"}],
            "formatters": [{"languages": ["json"], "command": ["npx", "prettier"]}, {"command": ["x"]}],
            "fileTemplates": [{"name": "Dockerfile", "extension": ".dockerfile", "body": ["FROM python", "$0"]}],
            "settings": [{"key": "host", "title": "Host", "default": "h"}, {"key": "1bad"}]})j";
        QString error;
        const std::optional<je::PluginInfo> info = je::parsePluginManifest(json, "C:/p/docker", false, &error);
        QVERIFY2(info.has_value(), qPrintable(error));
        QCOMPARE(info->formatVersion, 2);
        QCOMPARE(info->commands.size(), 1);
        QCOMPARE(info->commands[0].workingDirectory, QString("${projectRoot}"));
        QCOMPARE(info->commands[0].environment.first().second, QString("${input:Tag}"));
        QCOMPARE(info->formatters.size(), 1);
        QCOMPARE(info->fileTemplates.first().extension, QString("dockerfile"));
        QCOMPARE(info->fileTemplates.first().body, QString("FROM python\n$0"));
        QCOMPARE(info->settings.size(), 1);
        QCOMPARE(info->warnings.size(), 4);
        // 第 1 版的說明檔照常可讀 / A version-1 manifest still reads.
        QVERIFY(je::parsePluginManifest(R"({"id": "old", "languages": []})", "C:/p/old", false, &error).has_value());
    }

    void conditionsMatchFilesLanguagesAndProjectFiles() {
        je::CommandContext context;
        context.file = "C:/p/src/App.VUE";
        context.projectRoot = "C:/p";
        context.language = "vue";
        const je::PathExists exists = existsIn({"C:/p/package.json"});
        QVERIFY(je::commandApplies({{"*.vue"}, {}, {}}, context, exists));
        QVERIFY(!je::commandApplies({{"*.js"}, {}, {}}, context, exists));
        QVERIFY(je::commandApplies({{}, {"vue", "html"}, {"compose.yaml", "package.json"}}, context, exists));
        QVERIFY(!je::commandApplies({{}, {}, {"compose.yaml"}}, context, exists));
        QVERIFY(je::commandApplies({}, context, exists));
        context.file.clear();
        QVERIFY(!je::commandApplies({{"*.vue"}, {}, {}}, context, exists));
    }

    void templatesAndMarkersCannotPointOutsideTheProject() {
        QStringList warnings;
        const auto entries = je::parsePluginFileTemplates(array(R"j([
            {"name":"Bad", "extension":"../out"},
            {"name":"Bad", "extension":"path/name"},
            {"name":"Good", "extension":".test.js"}])j"), "sample", &warnings);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().extension, QString("test.js"));
        QCOMPARE(warnings.size(), 2);
        je::CommandContext context;
        context.projectRoot = "C:/project";
        QVERIFY(!je::commandApplies({{}, {}, {"../secret"}}, context, [](const QString&) { return true; }));
    }

    void commandExpansionHasAnAggregateSizeLimit() {
        je::CommandContext context;
        QVERIFY(je::substituteCommandArguments({"${python}", "-c", "print(1)"}, context).isEmpty());
        context.selection = QString(40000, 'a');
        QVERIFY(je::substituteCommandArguments({"tool", "${selection}", "${selection}"}, context).isEmpty());
        QVERIFY(je::substituteCommandText("${selection}${selection}", context).isEmpty());
    }

    void variablesAreSubstitutedAfterSplitting() {
        // 絕對路徑在 Windows 有磁碟機代號，在 Linux 只從 / 開始
        // Absolute paths carry a drive letter on Windows and start at / elsewhere.
#ifdef Q_OS_WIN
        const QString drive = QStringLiteral("C:");
#else
        const QString drive;
#endif
        je::CommandContext context;
        context.file = drive + "/My Project/a b.py";
        context.projectRoot = drive + "/My Project";
        context.line = 3;
        context.settings.insert("host", "me@server");
        context.inputs.insert("Tag", "v1 beta");
        const QStringList result = je::substituteCommandArguments(
            {"run", "${file}", "--line=${line}", "${selection}", "--sel=${selection}", "${setting:host}", "${input:Tag}", "${unknown}"},
            context);
        QCOMPARE(result, (QStringList{"run", QDir::toNativeSeparators(drive + "/My Project/a b.py"), "--line=3", "me@server", "v1 beta", "${unknown}"}));
        QCOMPARE(je::substituteCommandText("${fileBase}.${relativeFile}", context), QString("a b.a b.py"));
        QCOMPARE(je::commandInputPrompts({"${input:Tag}", "x${input:Name}", "${input:Tag}"}, {{"E", "${input:Env}"}}),
                 (QStringList{"Tag", "Name", "Env"}));
    }

    void programsAreFoundWithPathExtensions() {
        const je::PathExists exists = existsIn({"C:/venv/Scripts/ruff.exe", "C:/node/npm", "C:/node/npm.cmd", "C:/bin/tool"});
        const QStringList extensions = {".COM", ".EXE", ".BAT", ".CMD"};
        QCOMPARE(je::resolveCommandProgram("ruff", {"C:/venv/Scripts"}, {"C:/node"}, extensions, exists), QString("C:/venv/Scripts/ruff.exe"));
        // 沒副檔名的 npm 是給 Unix 殼層的腳本，Windows 上要找到 npm.cmd / The bare npm is a Unix script; Windows needs npm.cmd.
        QCOMPARE(je::resolveCommandProgram("npm", {}, {"C:/node"}, extensions, exists), QString("C:/node/npm.cmd"));
        QCOMPARE(je::resolveCommandProgram("tool", {}, {"C:/bin"}, {}, exists), QString("C:/bin/tool"));
        QVERIFY(je::resolveCommandProgram("missing", {}, {"C:/bin"}, extensions, exists).isEmpty());
    }

    void batchFilesNeverGoThroughAShellWithUnsafeArguments() {
#ifndef Q_OS_WIN
        // 其他平台沒有 cmd.exe：.cmd 照一般程式直接啟動 / No cmd.exe elsewhere: a .cmd starts directly like any program.
        const je::LaunchPlan direct = je::planLaunch("/opt/tools/build.cmd", {"a b", "x&y"}, [](const QString&) { return true; });
        QCOMPARE(direct.program, QString("/opt/tools/build.cmd"));
        QCOMPARE(direct.arguments, (QStringList{"a b", "x&y"}));
        QVERIFY(direct.nativeArguments.isEmpty() && direct.error.isEmpty());
        QSKIP("cmd.exe is Windows only");
#endif
        const je::PathExists exists = existsIn({"C:/node/npm.cmd", "C:/node/node.exe", "C:/node/node_modules/npm/bin/npx-cli.js"});
        const je::LaunchPlan npx = je::planLaunch("C:/node/npx.cmd", {"prettier", "a&b.js"}, exists);
        QCOMPARE(npx.program, QString("C:/node/node.exe"));
        QCOMPARE(npx.arguments, (QStringList{QDir::toNativeSeparators("C:/node/node_modules/npm/bin/npx-cli.js"), "prettier", "a&b.js"}));
        QVERIFY(npx.nativeArguments.isEmpty());
        const je::LaunchPlan other = je::planLaunch("C:/tools/build.cmd", {"a b", "x&y"}, exists);
        QVERIFY(other.error.isEmpty());
        QVERIFY(other.arguments.isEmpty());
        QVERIFY(other.nativeArguments.startsWith("/d /v:off /s /c \""));
        QVERIFY(other.nativeArguments.contains("\"a b\" \"x&y\""));
        QVERIFY(!je::planLaunch("C:/tools/build.cmd", {"100%"}, exists).error.isEmpty());
        QVERIFY(!je::planLaunch("C:/tools/build.cmd", {"say \"hi\""}, exists).error.isEmpty());
        QCOMPARE(je::planLaunch("C:/x/tool.exe", {"a"}, exists).program, QString("C:/x/tool.exe"));
    }

    void realNpmRunsThroughNodeWithoutCmd() {
#ifdef Q_OS_WIN
        const QStringList path = qEnvironmentVariable("PATH").split(u';', Qt::SkipEmptyParts);
        const je::PathExists exists = [](const QString& file) { return QFileInfo(file).isFile(); };
        const QString npm = je::resolveCommandProgram("npm", {}, path, {".COM", ".EXE", ".BAT", ".CMD"}, exists);
        if (npm.isEmpty() || !QFileInfo::exists(QFileInfo(npm).absolutePath() + "/node.exe")) {
            QSKIP("no Node.js install with npm beside node.exe on PATH");
        }
        const je::LaunchPlan plan = je::planLaunch(npm, {"--version"}, exists);
        QVERIFY(plan.program.endsWith("node.exe"));
        QProcess process;
        process.start(plan.program, plan.arguments);
        QVERIFY(process.waitForFinished(60000));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(QString::fromUtf8(process.readAllStandardOutput()).trimmed().contains(u'.'));
#else
        QSKIP("Windows only");
#endif
    }

    void aRealBatchFileGetsItsArgumentsIntact() {
#ifdef Q_OS_WIN
        QTemporaryDir dir;
        const QString batch = dir.filePath("echo args.cmd");
        QFile file(batch);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("@echo off\r\necho [%1][%2]\r\n");
        file.close();
        const je::LaunchPlan plan = je::planLaunch(batch, {"a b", "x&y|z"}, [](const QString& f) { return QFileInfo(f).isFile(); });
        QVERIFY(plan.error.isEmpty());
        QProcess process;
        process.setProgram(plan.program);
        process.setNativeArguments(plan.nativeArguments);
        process.start();
        QVERIFY(process.waitForFinished(30000));
        // 參數完整帶引號到達批次檔，& 與 | 沒有被 cmd 當成指令分隔 / The arguments arrive whole and quoted; cmd did not treat & or | as separators.
        QCOMPARE(QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed(), QString("[\"a b\"][\"x&y|z\"]"));
#else
        QSKIP("Windows only");
#endif
    }
};

QTEST_GUILESS_MAIN(TestPluginCommands)
#include "test_plugin_commands.moc"
