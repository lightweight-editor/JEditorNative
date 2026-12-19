#include "core/MicroPython.h"
#include "core/Settings.h"
#include "ui/MicroPythonPanel.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr int kWaitMs = 15000;
constexpr char kPortKey[] = "microPython/port";

const char* const kDeviceList = "COM3 None 0000:0000 Microsoft None\n"
                                "COM7 E6614C311B5A8B2F 2e8a:0005 MicroPython Board in FS mode\n"
                                "/dev/ttyUSB0 0001 10c4:ea60 Silicon Labs CP2102 USB to UART Bridge Controller\n";

// 替身 mpremote：讀 `connect <port>` 之後以 + 串接的命令，照真的 mpremote 的輸出格式回答
// A stand-in mpremote: reads the `+`-chained commands after `connect <port>` and answers in real mpremote's formats.
const char* const kFakeMpremote = R"j(import os, sys, time
args = sys.argv[1:]
if args == ['connect', 'list']:
    print('COM3 None 0000:0000 Microsoft None')
    print('COM7 E6614C311B5A8B2F 2e8a:0005 MicroPython Board in FS mode')
    print('/dev/ttyUSB0 0001 10c4:ea60 Silicon Labs CP2102 USB to UART Bridge Controller')
    sys.exit(0)
port = args[1]
commands, current = [], []
for arg in args[2:]:
    if arg == '+':
        commands.append(current)
        current = []
    else:
        current.append(arg)
commands.append(current)
for command in commands:
    if command[0] == 'run':
        source = open(command[1], encoding='utf-8').read()
        print('running ' + os.path.basename(command[1]) + ' on ' + port)
        while 'while True' in source:
            print('looping')
            time.sleep(0.1)
        print('\x1b[32mhello from board\x1b[0m')
    elif command[0] == 'soft-reset':
        print('soft reset done')
    elif command[0] == 'reset':
        print('hard reset done')
    elif command[0] == 'exec':
        print('exec ok' if "'lib'" in command[1] else 'exec without lib')
    elif command[:2] == ['fs', 'ls']:
        print('ls ' + command[2])
        if command[2] == ':':
            print('           0 lib/')
            print('         139 main.py')
        elif command[2] == ':lib':
            print('          52 helper.py')
    elif command[:2] == ['fs', 'cp'] and command[2].startswith(':'):
        with open(command[3], 'w') as target:
            target.write('board data')
    elif command[:2] == ['fs', 'cp']:
        print('cp ' + os.path.basename(command[2]) + ' ' + command[3])
    elif command[:2] in (['fs', 'rm'], ['fs', 'rmdir']):
        print(command[1] + ' ' + command[2])
    else:
        sys.stderr.write('refused by stand-in\n')
        sys.exit(1)
)j";

QAction* action(QWidget& panel, const QString& text) {
    for (auto* candidate : panel.findChildren<QAction*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

QMessageBox* visibleBox(QWidget& panel) {
    for (auto* box : panel.findChildren<QMessageBox*>()) {
        if (box->isVisible()) {
            return box;
        }
    }
    return nullptr;
}

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

}  // namespace

class TestMicroPython : public QObject {
    Q_OBJECT

private slots:
    void init() { je::openSettings()->remove(QLatin1String(kPortKey)); }

    void parsesDevicesAndMarksLikelyBoards() {
        const auto devices = je::parseMicroPythonDevices(QString::fromLatin1(kDeviceList) + "garbage\n-x None 2e8a:0005 A B\nCOM9 1 nothex B\n");
        QCOMPARE(devices.size(), 3);
        QCOMPARE(devices.at(0).port, QString("COM7"));
        QVERIFY(devices.at(0).likelyBoard);
        QCOMPARE(devices.at(0).serialNumber, QString("E6614C311B5A8B2F"));
        QCOMPARE(devices.at(0).vendorId, quint16(0x2E8A));
        QCOMPARE(devices.at(0).productId, quint16(0x0005));
        QCOMPARE(devices.at(0).manufacturer, QString("MicroPython"));
        QCOMPARE(devices.at(0).product, QString("Board in FS mode"));
        QCOMPARE(devices.at(1).port, QString("/dev/ttyUSB0"));
        QVERIFY(devices.at(1).likelyBoard);
        QCOMPARE(devices.at(1).manufacturer, QString("Silicon Labs"));
        QCOMPARE(devices.at(1).product, QString("CP2102 USB to UART Bridge Controller"));
        QCOMPARE(devices.at(2).port, QString("COM3"));
        QVERIFY(!devices.at(2).likelyBoard);
        QVERIFY(devices.at(2).serialNumber.isEmpty());
        QCOMPARE(devices.at(2).label(), QString("COM3 (Microsoft)"));
        const auto bare = je::parseMicroPythonDevices("COM9 None 303a:1001 None None");
        QCOMPARE(bare.size(), 1);
        QVERIFY(bare.first().likelyBoard);
        QCOMPARE(bare.first().label(), QString("COM9 (303A:1001)"));
        QVERIFY(je::likelyMicroPythonVendor(0x1A86));
        QVERIFY(je::likelyMicroPythonVendor(0x0403));
        QVERIFY(!je::likelyMicroPythonVendor(0x045E));
    }

    void parsesListingWithFoldersFirst() {
        const auto entries = je::parseMicroPythonListing("ls :\n         139 main.py\n          12 my file.py\r\n"
                                                         "           0 lib/\n   not a row\n           0 ../\n");
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(0).name, QString("lib"));
        QVERIFY(entries.at(0).directory);
        QCOMPARE(entries.at(1).name, QString("main.py"));
        QCOMPARE(entries.at(1).size, qint64(139));
        QVERIFY(!entries.at(1).directory);
        QCOMPARE(entries.at(2).name, QString("my file.py"));
    }

    void remotePathsStayRelativeToTheBoard() {
        QCOMPARE(je::normalizedRemotePath("").value_or("invalid"), QString());
        QCOMPARE(je::normalizedRemotePath("lib//x.py/").value_or("invalid"), QString("lib/x.py"));
        for (const QString& bad : QStringList{"../x", "a/../b", "./x", "/x", "-x", "a\nb", "a'b", "a\\b", "a\"b", QString(600, u'a')}) {
            QVERIFY2(!je::normalizedRemotePath(bad), qPrintable(bad));
        }
        QCOMPARE(je::joinRemotePath("", "a.py"), QString("a.py"));
        QCOMPARE(je::joinRemotePath("lib", "a.py"), QString("lib/a.py"));
    }

    void buildsArgumentsWithoutOptionsOrShell() {
        const QString local = QDir::temp().filePath("main.py");
        QCOMPARE(je::mpremoteDevicesArguments(), QStringList({"connect", "list"}));
        QCOMPARE(je::mpremoteListArguments("COM3", ""), QStringList({"connect", "COM3", "fs", "ls", ":"}));
        QCOMPARE(je::mpremoteListArguments("auto", "lib"), QStringList({"connect", "auto", "fs", "ls", ":lib"}));
        QCOMPARE(je::mpremoteUploadArguments("COM3", local, "main.py"), QStringList({"connect", "COM3", "fs", "cp", local, ":main.py"}));
        QCOMPARE(je::mpremoteDownloadArguments("COM3", "lib/a.py", local), QStringList({"connect", "COM3", "fs", "cp", ":lib/a.py", local}));
        QCOMPARE(je::mpremoteRemoveArguments("COM3", "a.py", false), QStringList({"connect", "COM3", "fs", "rm", ":a.py"}));
        QCOMPARE(je::mpremoteRemoveArguments("COM3", "lib", true), QStringList({"connect", "COM3", "fs", "rmdir", ":lib"}));
        QCOMPARE(je::mpremoteMakeDirectoryArguments("COM3", "lib"), QStringList({"connect", "COM3", "fs", "mkdir", ":lib"}));
        QCOMPARE(je::mpremoteRunArguments("/dev/ttyACM0", local), QStringList({"connect", "/dev/ttyACM0", "run", local}));
        QCOMPARE(je::mpremoteResetArguments("COM3", true), QStringList({"connect", "COM3", "soft-reset"}));
        QCOMPARE(je::mpremoteResetArguments("COM3", false), QStringList({"connect", "COM3", "reset"}));
        QCOMPARE(je::mpremoteReplArguments("COM3"), QStringList({"connect", "COM3", "repl"}));
        for (const QString& port : QStringList{"", "-p", "COM 3", "list", "+", "COM3\n"}) {
            QVERIFY2(je::mpremoteReplArguments(port).isEmpty(), qPrintable(port));
        }
        QVERIFY(je::mpremoteRunArguments("COM3", "main.py").isEmpty());
        QVERIFY(je::mpremoteUploadArguments("COM3", local, "").isEmpty());
        QVERIFY(je::mpremoteUploadArguments("COM3", local, "../main.py").isEmpty());
        QVERIFY(je::mpremoteRemoveArguments("COM3", "", false).isEmpty());
        QVERIFY(je::mpremoteDownloadArguments("COM3", "a.py", "-o").isEmpty());
    }

    void uploadsAreBatchedAfterTheirFolders() {
        const QDir base = QDir::temp();
        const QList<je::MicroPythonUpload> uploads{{base.filePath("a.py"), "a.py"},
                                                   {base.filePath("lib/b.py"), "lib/b.py"},
                                                   {base.filePath("lib/sub/c.py"), "lib/sub/c.py"}};
        QCOMPARE(je::remoteParentDirectories(uploads), QStringList({"lib", "lib/sub"}));
        const auto single = je::mpremoteUploadBatches("COM3", uploads);
        QCOMPARE(single.size(), 1);
        const QStringList batch = single.first();
        QCOMPARE(batch.mid(0, 3), QStringList({"connect", "COM3", "exec"}));
        QVERIFY(batch.at(3).contains("['lib','lib/sub']"));
        QCOMPARE(batch.count(QStringLiteral("+")), 3);
        QCOMPARE(batch.mid(batch.size() - 4), QStringList({"fs", "cp", base.filePath("lib/sub/c.py"), ":lib/sub/c.py"}));
        const auto split = je::mpremoteUploadBatches("COM3", uploads, 1);
        QCOMPARE(split.size(), 4);
        for (const QStringList& part : split) {
            QCOMPARE(part.mid(0, 2), QStringList({"connect", "COM3"}));
            QVERIFY(!part.contains(QStringLiteral("+")));
        }
        QVERIFY(je::mpremoteUploadBatches("COM3", {{base.filePath("x.py"), "../x.py"}}).isEmpty());
        QVERIFY(je::mpremoteUploadBatches("-p", uploads).isEmpty());
    }

    void collectsOnlyProjectPythonFiles() {
        QTemporaryDir project;
        write(project.filePath("main.py"), "print(1)\n");
        write(project.filePath("lib/util.py"), "X = 1\n");
        write(project.filePath("lib/data.txt"), "data\n");
        write(project.filePath(".venv/skip.py"), "\n");
        write(project.filePath("__pycache__/skip.py"), "\n");
        write(project.filePath("env2/pyvenv.cfg"), "home = x\n");
        write(project.filePath("env2/skip.py"), "\n");
        const je::MicroPythonProjectFiles files = je::collectMicroPythonFiles(project.path());
        QStringList remotes;
        for (const auto& file : files.files) {
            remotes.append(file.remote);
            QVERIFY(QFileInfo(file.local).isAbsolute());
        }
        QCOMPARE(remotes, QStringList({"main.py", "lib/util.py"}));
        QVERIFY(!files.truncated);
        QCOMPARE(files.bytes, qint64(15));
        const je::MicroPythonProjectFiles capped = je::collectMicroPythonFiles(project.path(), 1);
        QCOMPARE(capped.files.size(), 1);
        QVERIFY(capped.truncated);
        QVERIFY(je::collectMicroPythonFiles(QString()).files.isEmpty());
    }

    void panelListsBoardsBrowsesAndRuns() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        QString source = "print('hi')\n";
        const auto context = [&] { return je::MicroPythonPanel::Context{project.filePath("blink.py"), source, project.path()}; };
        je::MicroPythonPanel panel({}, context, {python, "-c", kFakeMpremote});
        panel.show();
        auto* devices = panel.findChild<QComboBox*>("microPythonDevices");
        QTRY_COMPARE_WITH_TIMEOUT(devices->count(), 4, kWaitMs);
        QCOMPARE(panel.port(), QString("COM7"));
        auto* files = panel.findChild<QTreeWidget*>("microPythonFiles");
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 2, kWaitMs);
        QCOMPARE(files->topLevelItem(0)->text(0), QString("lib"));
        QTRY_VERIFY(!panel.busy());
        files->topLevelItem(0)->setExpanded(true);
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItem(0)->childCount(), 1, kWaitMs);
        QCOMPARE(files->topLevelItem(0)->child(0)->text(0), QString("helper.py"));
        QTRY_VERIFY(!panel.busy());
        auto* output = panel.findChild<QPlainTextEdit*>("microPythonOutput");
        action(panel, "Run")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("hello from board"), kWaitMs);
        QVERIFY(output->toPlainText().contains("running blink.py on COM7"));
        QVERIFY(!output->toPlainText().contains(QChar(0x1b)));
        QTRY_VERIFY(!panel.busy());
        source = "while True:\n    pass\n";
        action(panel, "Run")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("looping"), kWaitMs);
        QVERIFY(action(panel, "Stop")->isEnabled());
        action(panel, "Stop")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("soft reset done"), kWaitMs);
        QTRY_VERIFY(!panel.busy());
        QSignalSpy repl(&panel, &je::MicroPythonPanel::replRequested);
        panel.openRepl();
        QCOMPARE(repl.size(), 1);
        QCOMPARE(repl.first().first().toStringList().mid(3), QStringList({"connect", "COM7", "repl"}));
    }

    void panelUploadsDownloadsAndDeletes() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        write(project.filePath("main.py"), "print(1)\n");
        write(project.filePath("lib/util.py"), "X = 1\n");
        const auto context = [&] { return je::MicroPythonPanel::Context{{}, {}, project.path()}; };
        je::MicroPythonPanel panel({}, context, {python, "-c", kFakeMpremote});
        panel.show();
        auto* files = panel.findChild<QTreeWidget*>("microPythonFiles");
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 2, kWaitMs);
        QTRY_VERIFY(!panel.busy());
        auto* output = panel.findChild<QPlainTextEdit*>("microPythonOutput");
        action(panel, "Upload Project")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(visibleBox(panel) != nullptr, kWaitMs);
        visibleBox(panel)->button(QMessageBox::Yes)->click();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("cp util.py :lib/util.py"), kWaitMs);
        QVERIFY(output->toPlainText().contains("exec ok"));
        QVERIFY(output->toPlainText().contains("cp main.py :main.py"));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.busy(), kWaitMs);
        const QString local = project.filePath("downloaded.py");
        panel.downloadTo("main.py", local);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(local), kWaitMs);
        QTRY_VERIFY(!panel.busy());
        files->setCurrentItem(files->topLevelItem(1));
        QVERIFY(action(panel, "Delete")->isEnabled());
        action(panel, "Delete")->trigger();
        QTRY_VERIFY(visibleBox(panel) != nullptr);
        visibleBox(panel)->button(QMessageBox::Yes)->click();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("rm :main.py"), kWaitMs);
    }

    void missingMpremoteIsReported() {
        je::MicroPythonPanel panel({}, {}, {QDir::temp().filePath("no-such-mpremote-program.exe")});
        QSignalSpy messages(&panel, &je::MicroPythonPanel::message);
        panel.refreshDevices();
        QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty(), kWaitMs);
        QCOMPARE(messages.last().first().toString(), QString("mpremote could not list the serial ports"));
        QVERIFY(!panel.busy());
    }
};

QTEST_MAIN(TestMicroPython)
#include "test_micropython.moc"
