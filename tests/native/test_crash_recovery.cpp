// 當機復原：備份未存檔的內容、辨認已經不在的工作階段、把內容放回編輯器，以及真的讓一個程式當掉並檢查它的報告。
// Crash recovery: backing up unsaved text, recognising sessions that are gone, putting the text back into the editor, and
// really crashing a program to check its report.
#include "core/CrashRecovery.h"
#include "core/CrashReport.h"
#include "ui/CodeEditor.h"
#include "ui/RecoveryController.h"

#include <QCoreApplication>
#include <QLockFile>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

constexpr int kProcessTimeoutMs = 60000;
constexpr char kCrashArgument[] = "--crash";
constexpr char kBackupArgument[] = "--backup-and-die";

void writeFile(const QString& path, const QByteArray& text) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) {
        qFatal("cannot write the test file");
    }
}

QString run(const QStringList& arguments) {
    QProcess process;
    process.start(QCoreApplication::applicationFilePath(), arguments);
    if (!process.waitForFinished(kProcessTimeoutMs)) {
        process.kill();
        process.waitForFinished();
        return QStringLiteral("timeout");
    }
    return process.exitStatus() == QProcess::CrashExit || process.exitCode() != 0 ? QStringLiteral("crashed") : QStringLiteral("ended");
}

// 子程序：照參數當掉 / The child process: crash as asked.
int crash(const char* kind, const char* folder) {
#ifdef Q_OS_WIN
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    je::installCrashReporter(QString::fromLocal8Bit(folder), "1.2.3");
    if (std::strcmp(kind, "fatal") == 0) {
        qFatal("the reason in words");
    }
    if (std::strcmp(kind, "abort") == 0) {
        std::abort();
    }
#ifdef Q_OS_WIN
    if (std::strcmp(kind, "heap") == 0) {
        // 釋放兩次，系統的堆積檢查會以 0xc0000374 結束程式 / Freed twice: the system's heap check ends the program with 0xc0000374.
        HANDLE heap = GetProcessHeap();
        void* block = HeapAlloc(heap, 0, 64);
        HeapFree(heap, 0, block);
        HeapFree(heap, 0, block);
        return 0;
    }
#endif
    volatile int* nowhere = nullptr;
    *nowhere = 1;
    return 0;
}

// 子程序：備份後不經正常結束就消失 / The child process: back up, then vanish without a normal exit.
int backUpAndDie(const char* folder, const char* document) {
    je::RecoverySession session(QString::fromLocal8Bit(folder));
    session.store(QString::fromLocal8Bit(document), QStringLiteral("unsaved 中文 text"));
    je::RecoverySession::waitForWrites();
    std::_Exit(3);
}

}  // namespace

class TestCrashRecovery : public QObject {
    Q_OBJECT

private slots:
    void aNormalExitLeavesNothingBehind() {
        QTemporaryDir dir;
        const QString base = dir.filePath("recovery");
        {
            je::RecoverySession session(base);
            je::RecoverySession::waitForWrites();
            QVERIFY(!QFileInfo::exists(base));
            session.store(dir.filePath("a.py"), "x = 1");
            session.store(dir.filePath("b.py"), "y = 1");
            je::RecoverySession::waitForWrites();
            QCOMPARE(QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
            // 還在執行的工作階段不能被別的視窗拿走 / A session that still runs must not be taken by another window.
            QVERIFY(je::collectAbandonedBackups(base).isEmpty());
            session.discard(dir.filePath("a.py"));
        }
        QVERIFY(je::collectAbandonedBackups(base).isEmpty());
        QVERIFY(QDir(base).entryList({"*.json"}, QDir::Files).isEmpty());
    }

    void backupsOfAKilledProcessAreOfferedUntilDecided() {
        QTemporaryDir dir;
        const QString base = dir.filePath("recovery");
        const QString document = dir.filePath("main.py");
        writeFile(document, "x = 1\n");
        QCOMPARE(run({kBackupArgument, base, document}), QString("crashed"));
        auto found = je::collectAbandonedBackups(base);
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().path, document);
        QCOMPARE(found.first().text, QString::fromUtf8("unsaved 中文 text"));
        QVERIFY(!found.first().changedOnDisk);
        // 沒有決定就下次再問；期間檔案改過會標出來 / Undecided backups come back, and say when the file changed meanwhile.
        writeFile(document, "x = 1\ny = 2\n");
        found = je::collectAbandonedBackups(base);
        QCOMPARE(found.size(), 1);
        QVERIFY(found.first().changedOnDisk);
        je::removeBackups(found);
        QVERIFY(je::collectAbandonedBackups(base).isEmpty());
    }

    void brokenBackupsAreIgnored() {
        QTemporaryDir dir;
        const QString pending = dir.filePath("recovery/pending");
        QVERIFY(QDir().mkpath(pending));
        writeFile(pending + "/a.json", "{");
        writeFile(pending + "/b.json", R"({"path": "relative.py", "text": "x"})");
        writeFile(pending + "/c.json", R"({"path": "C:/x.py"})");
        QVERIFY(je::collectAbandonedBackups(dir.filePath("recovery")).isEmpty());
    }

    void crashesLeaveAReport_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("access violation") << "memory";
        QTest::newRow("abort") << "abort";
        QTest::newRow("qFatal") << "fatal";
#ifdef Q_OS_WIN
        QTest::newRow("heap corruption") << "heap";
#endif
    }

    void crashesLeaveAReport() {
        QFETCH(QString, kind);
        QTemporaryDir dir;
        const QString folder = dir.filePath("crashes");
        QCOMPARE(run({kCrashArgument, kind, folder}), QString("crashed"));
        const QStringList reports = je::crashReports(folder);
        QCOMPARE(reports.size(), 1);
        QFile report(reports.first());
        QVERIFY(report.open(QIODevice::ReadOnly));
        const QByteArray text = report.readAll();
        QVERIFY2(text.contains("JEditor Native 1.2.3"), text.constData());
        QVERIFY2(text.contains("Stack:"), text.constData());
        QVERIFY2(text.contains("test_crash_recovery"), text.constData());
        QCOMPARE(text.contains("the reason in words"), kind == "fatal");
        QCOMPARE(text.contains("0xC0000374"), kind == "heap");
#ifdef Q_OS_WIN
        const QFileInfo dump(reports.first().chopped(3) + "dmp");
        QVERIFY(dump.isFile() && dump.size() > 0);
#endif
    }

    void onlyTheNewestReportsAreKept() {
        QTemporaryDir dir;
        for (const char* day : {"20260101", "20260102", "20260103"}) {
            writeFile(dir.filePath(QString("JEditorNative-%1-000000-1.txt").arg(day)), "x");
            writeFile(dir.filePath(QString("JEditorNative-%1-000000-1.dmp").arg(day)), "x");
        }
        je::pruneCrashReports(dir.path(), 1);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files, QDir::Name),
                 (QStringList{"JEditorNative-20260103-000000-1.dmp", "JEditorNative-20260103-000000-1.txt"}));
    }

    void theEditorBacksUpEditsAndGetsThemBack() {
        QTemporaryDir dir;
        qputenv("JEDITOR_CONFIG_DIR", dir.filePath("config").toUtf8());
        const QString document = dir.filePath("main.py");
        writeFile(document, "x = 1\n");
        const QString base = je::RecoveryController::backupFolder();
        const auto backups = [&base] {
            int count = 0;
            for (QDirIterator it(base, {"*.json"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext(); it.next()) {
                ++count;
            }
            return count;
        };
        {
            QWidget window;
            je::CodeEditor editor;
            QVERIFY(editor.loadFile(document, nullptr));
            je::RecoveryController recovery(&window, [&editor](const QString&) { return &editor; });
            recovery.setBackupDelay(10);
            recovery.attach(&editor);
            editor.insertPlainText("y = 2\n");
            QTRY_COMPARE(backups(), 1);
            QVERIFY(editor.save(nullptr));
            QTRY_COMPARE(backups(), 0);
        }
        QCOMPARE(run({kBackupArgument, base, document}), QString("crashed"));
        QWidget window;
        window.show();
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(document, nullptr));
        je::RecoveryController recovery(&window, [&editor](const QString&) { return &editor; });
        recovery.attach(&editor);
        recovery.offerRecovery();
        QTRY_VERIFY(window.findChild<QMessageBox*>());
        auto* box = window.findChild<QMessageBox*>();
        QVERIFY(box->informativeText().contains("main.py"));
        qobject_cast<QPushButton*>(box->defaultButton())->click();
        QTRY_COMPARE(editor.toPlainText(), QString::fromUtf8("unsaved 中文 text"));
        QVERIFY(editor.document()->isModified());
        editor.undo();
        QCOMPARE(editor.toPlainText(), QString("y = 2\nx = 1\n"));
    }
};

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], kCrashArgument) == 0) {
        QCoreApplication app(argc, argv);
        return crash(argv[2], argv[3]);
    }
    if (argc == 4 && std::strcmp(argv[1], kBackupArgument) == 0) {
        QCoreApplication app(argc, argv);
        return backUpAndDie(argv[2], argv[3]);
    }
    QTEST_SET_MAIN_SOURCE_PATH
    QApplication app(argc, argv);
    TestCrashRecovery test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_crash_recovery.moc"
