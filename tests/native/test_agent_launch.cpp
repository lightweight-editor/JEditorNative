// 啟動代理：指令的參數、npm 的批次檔、尋找程式，以及給 Claude Code 的 hook 檔案。
// Starting an agent: the command's arguments, npm's batch files, finding the program, and the hooks file for Claude Code.

#include "core/AgentLaunch.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void touch(const QString& path, const QByteArray& content = "x") {
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
    file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
}

#ifdef Q_OS_WIN
constexpr char kBatch[] = "@ECHO off\r\nIF EXIST \"%dp0%\\node.exe\" (\r\n  SET \"_prog=%dp0%\\node.exe\"\r\n)\r\n"
                          "endLocal & goto #_undefined_# 2>NUL || title %COMSPEC% & \"%_prog%\"  \"%dp0%\\node_modules\\@google\\gemini-cli\\gemini.js\" %*\r\n";
#endif

}  // namespace

class TestAgentLaunch : public QObject {
    Q_OBJECT

private slots:
    void namesTheAgent() {
        QCOMPARE(je::agentName("claude --model opus"), QString("Claude Code"));
        QCOMPARE(je::agentName(R"("C:/Program Files/codex.exe" -a never)"), QString("Codex"));
        QCOMPARE(je::agentName("aider"), QString("aider"));
    }

    void thePromptStaysOneArgument() {
        const QString prompt = "--fix & \"quotes\" %PATH%\nsecond line";
        QCOMPARE(je::agentArguments("claude --model opus", prompt, "h.json"), QStringList({"--model", "opus", "--settings", "h.json", "--", prompt}));
        // 使用者自己指定的設定優先 / The user's own settings win.
        QCOMPARE(je::agentArguments("claude --settings mine.json", {}, "h.json"), QStringList({"--settings", "mine.json"}));
        QCOMPARE(je::agentArguments("codex", prompt, "h.json"), QStringList({"--", prompt}));
        QCOMPARE(je::agentArguments("gemini", prompt, "h.json"), QStringList({"--prompt-interactive=" + prompt}));
        QCOMPARE(je::agentArguments("codex", {}, "h.json"), QStringList());
    }

    void programsInsideTheProjectDoNotCount() {
        QTemporaryDir dir;
#ifdef Q_OS_WIN
        const QString suffix = QStringLiteral(".exe");
#else
        const QString suffix;
#endif
        const QString project = dir.filePath("project");
        touch(project + "/bin/claude" + suffix);
        QProcessEnvironment environment;
        environment.insert("PATH", project + "/bin");
        QCOMPARE(je::findAgentProgram("claude", environment, project), QStringList());
        touch(dir.filePath("tools/claude" + suffix));
        environment.insert("PATH", project + "/bin" + QDir::listSeparator() + dir.filePath("tools"));
        const QStringList found = je::findAgentProgram("claude", environment, project);
        QCOMPARE(found.size(), 1);
        QCOMPARE(QFileInfo(found.first()).canonicalFilePath(), QFileInfo(dir.filePath("tools/claude" + suffix)).canonicalFilePath());
        QCOMPARE(je::findAgentProgram(dir.filePath("tools/claude" + suffix), environment, project), QStringList(dir.filePath("tools/claude" + suffix)));
        QCOMPARE(je::findAgentProgram("bin/claude", environment, project), QStringList());
    }

#ifdef Q_OS_WIN
    void npmBatchFilesRunThroughNode() {
        QCOMPARE(je::npmEntryPoint(kBatch), QString("node_modules/@google/gemini-cli/gemini.js"));
        QCOMPARE(je::npmEntryPoint("@echo off\r\nstart something %*"), QString());
        QTemporaryDir dir;
        touch(dir.filePath("gemini.cmd"), kBatch);
        touch(dir.filePath("node_modules/@google/gemini-cli/gemini.js"));
        touch(dir.filePath("node.exe"));
        touch(dir.filePath("odd.cmd"), "@echo off\r\nstart something %*");
        QProcessEnvironment environment;
        environment.insert("PATH", dir.path());
        const QStringList found = je::findAgentProgram("gemini", environment, "C:/project");
        QCOMPARE(found.size(), 2);
        QVERIFY(found.first().endsWith("node.exe"));
        QCOMPARE(found.last(), dir.filePath("node_modules/@google/gemini-cli/gemini.js"));
        // 看不懂的批次檔不執行 / A batch file that cannot be understood is not run.
        QCOMPARE(je::findAgentProgram("odd", environment, "C:/project"), QStringList());
        QCOMPARE(je::findAgentProgram(dir.filePath("gemini.cmd"), environment, "C:/project"), QStringList());
    }
#endif

    void theHooksFileIsWrittenOnce() {
        QTemporaryDir dir;
        const QString path = je::writeClaudeHooks(dir.filePath("agent-hooks"), "C:/x/JEditorMcp.exe");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(file.readAll()).object().value("hooks").toObject().contains("Stop"));
        const QDateTime written = QFileInfo(path).lastModified();
        QTest::qWait(20);
        QCOMPARE(je::writeClaudeHooks(dir.filePath("agent-hooks"), "C:/x/JEditorMcp.exe"), path);
        QCOMPARE(QFileInfo(path).lastModified(), written);
    }
};

QTEST_GUILESS_MAIN(TestAgentLaunch)
#include "test_agent_launch.moc"
