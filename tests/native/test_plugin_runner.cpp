#include "core/BackgroundTasks.h"
#include "core/EditorConfig.h"
#include "core/PluginExecution.h"
#include "core/PluginRegistry.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/PluginCommands.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <QtTest>

namespace {

constexpr char kPanelCommands[] = R"j({"id":"sample","name":"Sample","formatVersion":2,
    "commands":[
        {"id":"one","title":"One","menu":"Tools","command":["${python}","one & two"],
         "when":{"projectFiles":["marker.toml"]},"output":"terminal"},
        {"id":"two","title":"Two","menu":"Tools","command":["${python}"],"output":"run"}
    ]})j";

constexpr char kCommands[] = R"j({"id":"sample","name":"Sample","formatVersion":2,
    "commands":[
        {"id":"wait","title":"Wait","output":"replaceDocument",
         "command":["${python}","-c","import time; open('running','w').close(); time.sleep(20); print('late')"]},
        {"id":"replace","title":"Replace","output":"replaceDocument","command":["${python}","-c","print('old')"]},
        {"id":"large","title":"Large","output":"replaceDocument","command":["${python}","-c","print('X'*1500000)"]},
        {"id":"log","title":"Log","output":"log","command":["${python}","-c","print('X'*1500000)"]}
    ],
    "formatters":[
        {"languages":["python"],"when":{"projectFiles":["missing"]},"command":["${python}","-c","print('wrong')"]},
        {"languages":["python"],"command":["${python}","${pluginDir}/format.py"]}
    ]})j";

void writeFile(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestPluginRunner : public QObject {
    Q_OBJECT

private slots:
    void editorConfigRulesDriveIndentationAndSaving() {
        QTemporaryDir dir;
        const QString path = dir.filePath("a.py");
        writeFile(path, "x = 1");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        je::EditorConfigRules rules;
        rules.useTabs = true;
        rules.indentSize = 4;
        rules.lineSeparator = "\r\n";
        rules.insertFinalNewline = false;
        rules.trimTrailingWhitespace = true;
        editor.applyEditorConfig(rules);
        QVERIFY(!editor.document()->isModified());
        QTextCursor cursor = editor.textCursor();
        cursor.movePosition(QTextCursor::End);
        editor.setTextCursor(cursor);
        QTest::keyClicks(&editor, "  ");
        QTest::keyClick(&editor, Qt::Key_Return);
        QTest::keyClicks(&editor, "if y:");
        QTest::keyClick(&editor, Qt::Key_Return);
        QTest::keyClicks(&editor, "z");
        QVERIFY(editor.save(nullptr));
        // 行尾空白去掉、縮排是 tab、換行是 CRLF、結尾不補換行 / Trailing spaces gone, a tab indent, CRLF, no final newline.
        QCOMPARE(readFile(path), QByteArray("x = 1\r\nif y:\r\n\tz"));
    }

    void editorConfigArrivesAfterOpenAndNeverRedecodesLaterEdits() {
        QTemporaryDir profile;
        qputenv("JEDITOR_CONFIG_DIR", profile.path().toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("JEDITOR_CONFIG_DIR"); });
        QTemporaryDir dir;
        writeFile(dir.filePath(".editorconfig"), "root = true\n[*.txt]\nindent_size = 7\ncharset = latin1\nend_of_line = crlf\n");
        writeFile(dir.filePath("first.txt"), "first\n");
        writeFile(dir.filePath("second.txt"), "second\n");
        je::MainWindow window;
        auto* first = window.openFile(dir.filePath("first.txt"));
        QVERIFY(first);
        QVERIFY(first->indentWidth() != 7);
        const auto encoding = first->encodingName();
        first->insertPlainText("edited ");
        auto* second = window.openFile(dir.filePath("second.txt"));
        QVERIFY(second);
        QTRY_COMPARE(first->indentWidth(), 7);
        QTRY_COMPARE(second->indentWidth(), 7);
        QCOMPARE(first->currentText(), QString("edited first\n"));
        QCOMPARE(first->encodingName(), encoding);
        QCOMPARE(first->lineSeparator(), QString("\n"));
        QCOMPARE(second->encodingName(), QString("ISO-8859-1"));
        QCOMPARE(second->lineSeparator(), QString("\r\n"));
    }


    void replacementJobsAreCancellableAndIgnoreStaleOrExcessiveOutput() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFile::exists(python)) {
            QSKIP("No test interpreter");
        }
        QTemporaryDir config;
        qputenv("JEDITOR_CONFIG_DIR", config.path().toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("JEDITOR_CONFIG_DIR"); });
        writeFile(config.filePath("plugins/sample/plugin.json"), kCommands);
        je::PluginRegistry::instance().reload();
        QTemporaryDir project;
        const auto path = project.filePath("doc.txt");
        writeFile(path, "safe\n");
        QMainWindow window;
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QStringList log;
        QString status;
        je::PluginCommandManager::Hooks hooks;
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.projectRoot = [&project] { return project.path(); };
        hooks.python = [python] { return python; };
        hooks.log = [&log](const QString& text) { log.append(text); };
        hooks.status = [&status](const QString& text) { status = text; };
        je::PluginCommandManager manager(&window, hooks);
        manager.rebuild();
        const auto commands = manager.actions();
        QCOMPARE(commands.size(), 4);
        auto& tasks = je::BackgroundTasks::instance();
        commands.at(0)->trigger();
        QCOMPARE(tasks.active().size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(project.filePath("running")), 5000);
        tasks.cancel(tasks.active().first().id);
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 5000);
        QCOMPARE(editor.currentText(), QString("safe\n"));
        commands.at(1)->trigger();
        editor.insertPlainText("later ");
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 5000);
        QCOMPARE(editor.currentText(), QString("later safe\n"));
        QVERIFY(status.contains("changed"));
        commands.at(2)->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 5000);
        QVERIFY(status.contains("too large"));
        QCOMPARE(editor.currentText(), QString("later safe\n"));
        commands.at(3)->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 5000);
        QVERIFY(!log.isEmpty());
        QVERIFY(log.last().startsWith("Log (exit 0)"));
        QVERIFY(log.last().size() < 200000);
        QVERIFY(log.last().contains("…"));
    }

    void formatterResolvesPluginDirectoryAndSkipsUnavailableProjectMarkers() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFile::exists(python)) {
            QSKIP("No test interpreter");
        }
        QTemporaryDir config;
        qputenv("JEDITOR_CONFIG_DIR", config.path().toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("JEDITOR_CONFIG_DIR"); });
        writeFile(config.filePath("plugins/sample/plugin.json"), kCommands);
        writeFile(config.filePath("plugins/sample/format.py"), "import sys\nprint(sys.stdin.read().strip().upper())\n");
        je::PluginRegistry::instance().reload();
        QMainWindow window;
        QTemporaryDir project;
        const auto path = project.filePath("doc.py");
        writeFile(path, "data\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        je::PluginCommandManager::Hooks hooks;
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.projectRoot = [&project] { return project.path(); };
        hooks.python = [python] { return python; };
        hooks.log = [](const QString&) {};
        hooks.status = [](const QString&) {};
        je::PluginCommandManager manager(&window, hooks);
        manager.rebuild();
        QVERIFY(manager.formatWithPlugin(&editor, QString()));
        auto& tasks = je::BackgroundTasks::instance();
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 5000);
        QCOMPARE(editor.currentText(), QString("DATA\n"));
        editor.undo();
        QCOMPARE(editor.currentText(), QString("data\n"));
        manager.rebuild();
        QCOMPARE(manager.actions().size(), 4);
    }


    void templateJobsValidatePathsAndPreserveExistingFiles() {
        QTemporaryDir project;
        const je::PluginFileTemplate entry{"sample", "Sample", "txt", "${NAME}\n$0body\n"};
        const std::atomic_bool go = false;
        const std::atomic_bool stop = true;
        using Outcome = je::ProjectFileResult::Outcome;
        const auto make = [&](const QString& name, const std::atomic_bool& token) {
            return je::createPluginFile({entry, project.path(), project.path(), name}, token);
        };
        QCOMPARE(make("../outside", go).file.outcome, Outcome::UnsafePath);
        QCOMPARE(make("sub/item", stop).file.outcome, Outcome::Cancelled);
        QVERIFY(!QFile::exists(project.filePath("sub/item.txt")));
        const auto made = make("sub/item", go);
        QCOMPARE(made.file.outcome, Outcome::Applied);
        QCOMPARE(made.file.destination, project.filePath("sub/item.txt"));
        QCOMPARE(made.caret, 5);
        QCOMPARE(readFile(made.file.destination), QByteArray("item\nbody\n"));
        writeFile(made.file.destination, "existing");
        QCOMPARE(make("sub/item.txt", go).file.outcome, Outcome::AlreadyExists);
        QCOMPARE(readFile(made.file.destination), QByteArray("existing"));
    }


    void menuQueriesUseOneSnapshotAndRecheckMarkersBeforeLaunch() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFile::exists(python)) {
            QSKIP("No test interpreter");
        }
        QTemporaryDir config;
        qputenv("JEDITOR_CONFIG_DIR", config.path().toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("JEDITOR_CONFIG_DIR"); });
        writeFile(config.filePath("plugins/sample/plugin.json"), kPanelCommands);
        je::PluginRegistry::instance().reload();
        QTemporaryDir project;
        const auto marker = project.filePath("marker.toml");
        writeFile(marker, "yes");
        QMainWindow window;
        auto* tools = window.menuBar()->addMenu("&Tools");
        int snapshots = 0;
        QStringList launched;
        QString status;
        je::PluginCommandManager::Hooks hooks;
        hooks.currentEditor = [&snapshots] { ++snapshots; return nullptr; };
        hooks.projectRoot = [&project] { return project.path(); };
        hooks.python = [python] { return python; };
        hooks.runInTerminal = [&](const QStringList& command, const QString&, const QProcessEnvironment&, const QString&) {
            launched = command;
        };
        hooks.status = [&status](const QString& text) { status = text; };
        je::PluginCommandManager manager(&window, hooks);
        manager.rebuild();
        auto* command = manager.actions().first();
        const auto visible = [&] {
            const int before = snapshots;
            emit tools->aboutToShow();
            return command->isVisible() && snapshots == before + 1;
        };
        QTRY_VERIFY(visible());
        emit tools->aboutToHide();
        command->trigger();
        QVERIFY(launched.isEmpty());
        QTRY_COMPARE(launched.size(), 2);
        QCOMPARE(launched.last(), QString("one & two"));
        QVERIFY(QFile::remove(marker));
        launched.clear();
        command->trigger();
        QTRY_VERIFY(status.contains("does not apply"));
        QVERIFY(launched.isEmpty());
        manager.refreshProjectMarkers();
        QTRY_VERIFY(!visible());
    }

    void builtInAssetsUseAReusableWorkerDirectory() {
        je::PluginResources resources;
        const auto& registry = je::PluginRegistry::instance();
        const auto folder = registry.plugins().first().directory;
        QVERIFY(folder.startsWith(":/"));
        const auto files = QtConcurrent::run([&] {
            const std::atomic_bool token = false;
            QString error;
            const auto first = resources.directory(folder, token, &error);
            return QStringList{first, resources.directory(folder, token, &error), error};
        }).result();
        QVERIFY2(!files.first().isEmpty(), qPrintable(files.last()));
        QVERIFY(!files.first().startsWith(":/"));
        QCOMPARE(files.at(1), files.first());
        const auto bytes = readFile(QDir(folder).filePath("plugin.json"));
        QVERIFY(!bytes.isEmpty());
        QCOMPARE(readFile(QDir(files.first()).filePath("plugin.json")), bytes);
    }

    void aCommandPipesTheSelectionThroughAProgram() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir config;
        qputenv("JEDITOR_CONFIG_DIR", config.path().toUtf8());
        writeFile(config.filePath("plugins/upper/plugin.json"), R"j({"id": "upper", "name": "Upper", "formatVersion": 2,
            "commands": [{"id": "upper", "title": "Upper Case", "menu": "Tools/Text",
                          "command": ["${python}", "-c", "import sys; sys.stdout.write(sys.stdin.read().upper())"],
                          "output": "replaceSelection", "shortcut": "Ctrl+Alt+Shift+U"}]})j");
        je::PluginRegistry::instance().reload();
        QMainWindow window;
        window.menuBar()->addMenu("&Tools");
        QTemporaryDir project;
        const QString path = project.filePath("t.txt");
        writeFile(path, "keep shout keep");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QStringList log;
        je::PluginCommandManager::Hooks hooks;
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.projectRoot = [&project] { return project.path(); };
        hooks.python = [python] { return python; };
        hooks.log = [&log](const QString& text) { log.append(text); };
        hooks.status = [](const QString&) {};
        je::PluginCommandManager manager(&window, hooks);
        manager.rebuild();
        QCOMPARE(manager.actions().size(), 1);
        QAction* action = manager.actions().first();
        QCOMPARE(action->property("jeKeymapName").toString(), QString("plugin.upper.upper"));
        QCOMPARE(action->shortcut(), QKeySequence("Ctrl+Alt+Shift+U"));
        QTextCursor cursor(editor.document());
        cursor.setPosition(5);
        cursor.setPosition(10, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        action->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), QString("keep SHOUT keep"), 30000);
        editor.undo();
        QCOMPARE(editor.currentText(), QString("keep shout keep"));
        qunsetenv("JEDITOR_CONFIG_DIR");
    }
};

QTEST_MAIN(TestPluginRunner)
#include "test_plugin_runner.moc"
