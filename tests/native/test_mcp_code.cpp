// MCP 的程式碼工具，用真正的語言伺服器：答案要反映磁碟與編輯器現在的內容，不能是舊的。
// The MCP code tools with real language servers: answers must reflect what is on disk and in the editor now, never something old.
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspNavigation.h"
#include "core/Checkpoints.h"
#include "core/OwnEdits.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"

#include "GitFixture.h"
#include "McpClient.h"
#include "RestoreWorkingDirectory.h"

#include <QSettings>
#include <QTemporaryDir>

using mcp_fixture::allow;
using mcp_fixture::Client;
using mcp_fixture::writeFile;

namespace {

QString read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).remove(u'\r') : QString();
}

void addServers() {
    QTest::addColumn<QString>("command");
    QTest::newRow("ty") << (qEnvironmentVariableIsSet("JEDITOR_TEST_TY") ? u'"' + qEnvironmentVariable("JEDITOR_TEST_TY") + "\" server" : QString());
    const QString pyright = je::findProgram("basedpyright-langserver", {});
    QTest::newRow("basedpyright") << (pyright.isEmpty() ? QString() : u'"' + pyright + "\" --stdio");
}

}  // namespace

class TestMcpCode : public QObject {
    Q_OBJECT

private slots:
    void namesAreFoundOnTheirLine() {
        QCOMPARE(je::symbolColumn(u"value = values.value", u"value"), 0);
        QCOMPARE(je::symbolColumn(u"values = value", u"value"), 9);
        QCOMPARE(je::symbolColumn(u"x = self.items.append(1)", u"items.append"), 15);
        QCOMPARE(je::symbolColumn(u"values", u"value"), -1);
        QCOMPARE(je::symbolColumn(u"value", QStringView()), -1);
    }

    void answersFollowTheDiskAndTheEditor_data() { addServers(); }

    void answersFollowTheDiskAndTheEditor() {
        QFETCH(QString, command);
        if (command.isEmpty()) {
            QSKIP("this language server is not installed");
        }
        je::openSettings()->setValue(QString(je::settings_keys::kServerPrefix) + "python", command);
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const QString root = QDir::cleanPath(dir.path());
        writeFile(root + "/pyproject.toml", "[project]\nname = 'sample'\nversion = '1'\n");
        writeFile(root + "/helpers.py", "def helper(count: int) -> int:\n    return count\n");
        writeFile(root + "/broken.py", "from helpers import helper\n\nhelper(1)\n\n\ndef wrong() -> int:\n    return 'text'\n");
        je::MainWindow window;
        window.startWith(root);
        Client client(root);
        // 沒開啟的檔案也要真的檢查，不能回答「沒有問題」 / A file that is not open is really checked instead of called free of problems.
        const QString problems = client.call("get_problems", {{"path", "broken.py"}});
        QVERIFY2(problems.contains("broken.py:7:"), qPrintable(problems));
        QVERIFY(!problems.contains("No complete result"));
        // 別的程式改了它依賴的檔案，下一次查詢就要反映 / Another program changes the file it depends on; the next question must show it.
        writeFile(root + "/helpers.py", "def helper(count: str) -> str:\n    return count\n");
        const QString after = client.call("get_problems", {{"path", "broken.py"}});
        QVERIFY2(after.contains("broken.py:3:"), qPrintable(after));
        // 編輯器裡還沒存檔的內容優先 / Text in the editor that is not saved yet comes first.
        auto* editor = window.openFile(root + "/broken.py");
        QTRY_VERIFY(editor != nullptr && !editor->isLoading());
        editor->setPlainText("from helpers import helper\n\nprint(helper('a'))\n");
        const QString fixed = client.call("get_problems", {{"path", "broken.py"}});
        QVERIFY2(!fixed.contains("broken.py:3:") && !fixed.contains("broken.py:7:"), qPrintable(fixed));
        QVERIFY(client.call("get_problems", {{"path", "notes.txt"}}).contains("no language server is available"));
    }

    void symbolsAreFoundAndRenamed_data() { addServers(); }

    void symbolsAreFoundAndRenamed() {
        QFETCH(QString, command);
        if (command.isEmpty()) {
            QSKIP("this language server is not installed");
        }
        je::openSettings()->setValue(QString(je::settings_keys::kServerPrefix) + "python", command);
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const QString root = QDir::cleanPath(dir.path());
        const QByteArray helpers = "def helper(count: int) -> int:\n    return count\n";
        const QByteArray use = "from helpers import helper\n\nprint(helper(1))\n";
        const QByteArray unsaved = "from helpers import helper\n\nhelper(2)\n";
        writeFile(root + "/pyproject.toml", "[project]\nname = 'sample'\nversion = '1'\n");
        writeFile(root + "/helpers.py", helpers);
        writeFile(root + "/use.py", use);
        writeFile(root + "/clean.py", use);
        writeFile(root + "/unsaved.py", unsaved);
        je::MainWindow window;
        window.startWith(root);
        auto* clean = window.openFile(root + "/clean.py");
        auto* dirty = window.openFile(root + "/unsaved.py");
        QTRY_VERIFY(clean != nullptr && dirty != nullptr && !clean->isLoading() && !dirty->isLoading());
        dirty->appendPlainText("# mine");
        Client client(root);
        const QJsonObject here{{"path", "use.py"}, {"line", 3}, {"symbol", "helper"}};
        QString references;
        // 伺服器剛啟動時結果會註明可能不完整，再問一次就好 / Just after the start the result says that it may be incomplete; ask again.
        QTRY_VERIFY2((references = client.call("find_references", here)).contains("use.py:3:7: print(helper(1))") && references.contains("clean.py:3:7")
                         && references.contains("helpers.py:1:5: def helper"), qPrintable(references));
        QCOMPARE(client.call("go_to_definition", here), QString("helpers.py:1:5: def helper(count: int) -> int:"));
        QVERIFY(client.call("get_symbols", {{"path", "helpers.py"}}).contains("helper (line 1)"));
        QVERIFY(client.call("find_references", {{"path", "use.py"}, {"line", 2}, {"symbol", "helper"}}).contains("Line 2 does not contain"));

        QJsonObject rename = here;
        rename.insert("new_name", "helped");
        const QString preview = client.call("preview_rename", rename);
        QVERIFY2(preview.contains("in 4 files would change") && preview.contains("helpers.py:1:5"), qPrintable(preview));
        QCOMPARE(read(root + "/helpers.py"), QString::fromUtf8(helpers));
        // 只能讀取時不能改 / Not without the permission to change files.
        QVERIFY(client.call("rename_symbol", rename).contains("needs the \"change\" permission"));
        allow(window, "Read, Run and Change Files");
        const QString renamed = client.call("rename_symbol", rename);
        QVERIFY2(!client.failed && renamed.startsWith("Changed 4 files.") && renamed.contains("unsaved.py"), qPrintable(renamed));
        QCOMPARE(read(root + "/helpers.py"), QString("def helped(count: int) -> int:\n    return count\n"));
        QCOMPARE(read(root + "/use.py"), QString("from helpers import helped\n\nprint(helped(1))\n"));
        QCOMPARE(read(root + "/clean.py"), QString("from helpers import helped\n\nprint(helped(1))\n"));
        // 使用者還沒存檔的內容只改在編輯器裡 / What the user had not saved is changed in the editor only.
        QCOMPARE(read(root + "/unsaved.py"), QString::fromUtf8(unsaved));
        QVERIFY(dirty->toPlainText().contains("helped(2)"));
        // 審查時，只有使用者自己打的字不必再看 / A review leaves out what the user typed, and nothing else.
        QString error;
        QVERIFY2(dirty->save(&error), qPrintable(error));
        const je::CheckpointStore store = je::openCheckpointStore(je::checkpointContext(root), QDir(je::configDirectory()).filePath("checkpoints"), &error);
        QVERIFY2(store.isValid(), qPrintable(error));
        // 第二筆是存檔時補上的檔尾換行 / The second one is the final newline that saving adds.
        QTRY_COMPARE(je::readOwnEdits(store, "unsaved.py").size(), 2);
        const je::OwnEdit own = je::readOwnEdits(store, "unsaved.py").first();
        QVERIFY2(own.after.contains("# mine") && own.after.contains("helper(2)") && !own.after.contains("helped"), qPrintable(own.after));
        for (const char* changed : {"clean.py", "use.py", "helpers.py"}) {
            QVERIFY2(je::readOwnEdits(store, changed).isEmpty(), changed);
        }
    }

    void changedFilesAreCheckedTogether() {
        const QString git = je::findProgram("git", {});
        const QString pyright = je::findProgram("basedpyright-langserver", {});
        if (git.isEmpty() || pyright.isEmpty()) {
            QSKIP("git or basedpyright is not installed");
        }
        je::openSettings()->setValue(QString(je::settings_keys::kServerPrefix) + "python", u'"' + pyright + "\" --stdio");
        TestRepo repo;
        const RestoreWorkingDirectory restore;
        repo.init();
        const QString root = QDir::cleanPath(repo.dir.path());
        writeFile(root + "/new.py", "def wrong() -> int:\n    return 'text'\n");
        writeFile(root + "/huge.log", QByteArray(5 * 1024 * 1024, 'x'));
        je::MainWindow window;
        window.startWith(root);
        Client client(root);
        const QString problems = client.call("get_problems");
        QVERIFY2(problems.contains("new.py:2:") && problems.contains("in 1 checked files"), qPrintable(problems));
        QVERIFY2(problems.contains("Some new files were left out"), qPrintable(problems));
    }
};

QTEST_MAIN(TestMcpCode)
#include "test_mcp_code.moc"
