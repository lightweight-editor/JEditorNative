#include "core/EditorConfig.h"
#include "core/PluginRegistry.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/PluginCommands.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QMainWindow>
#include <QMenuBar>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

namespace {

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
