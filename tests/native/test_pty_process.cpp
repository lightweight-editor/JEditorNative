#include "core/PtyProcess.h"

#include <QCoreApplication>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

constexpr DWORD kCloseGraceMs = 1500;
constexpr int kTimeoutMs = 15000;
constexpr int kColumns = 80;
constexpr int kResizedColumns = 97;
constexpr int kResizedRows = 31;
constexpr int kBurstBlocks = 10;
constexpr int kLinesPerBlock = 256;
constexpr int kRows = 24;
constexpr int kReleased = 41;
constexpr int kCallerWasBlocked = 42;
HANDLE released = nullptr;

BOOL WINAPI onClose(DWORD event) {
    if (event != CTRL_CLOSE_EVENT) {
        return FALSE;
    }
    ExitProcess(WaitForSingleObject(released, kCloseGraceMs) == WAIT_OBJECT_0 ? kReleased : kCallerWasBlocked);
}

int child(const QStringList& args) {
    released = OpenEventW(SYNCHRONIZE, FALSE, args.at(2).toStdWString().c_str());
    if (!released || !SetConsoleCtrlHandler(onClose, TRUE)) {
        return 2;
    }
    QFile pid(args.at(3));
    if (!pid.open(QIODevice::WriteOnly)) {
        return 3;
    }
    pid.write(QByteArray::number(GetCurrentProcessId()));
    pid.close();
    Sleep(kTimeoutMs);
    return 4;
}

bool print(const QString& text) {
    const auto count = static_cast<DWORD>(text.size());
    DWORD written = 0;
    return WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), text.utf16(), count, &written, nullptr) && written == count;
}

int respondToResize() {
    if (!print(QStringLiteral("READY\r\n"))) {
        return 5;
    }
    wchar_t input[128]{};
    DWORD read = 0;
    if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), input, static_cast<DWORD>(std::size(input)), &read, nullptr)) {
        return 6;
    }
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        return 7;
    }
    const auto line = QString::fromWCharArray(input, static_cast<int>(read)).trimmed();
    const auto value = QStringLiteral("GOT-%1-%2x%3\r\n").arg(line).arg(info.dwSize.X).arg(info.dwSize.Y);
    return print(value) ? 0 : 8;
}

int burst(const QString& eventName, const QString& marker) {
    HANDLE done = OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName.toStdWString().c_str());
    if (!done) {
        return 9;
    }
    const QString block = QStringLiteral("1234567890123456789012345678901234567890\r\n").repeated(kLinesPerBlock);
    for (int i = 0; i < kBurstBlocks; ++i) {
        if (!print(block)) {
            return 10;
        }
    }
    if (!print(marker + QStringLiteral("\r\n"))) {
        return 11;
    }
    SetEvent(done);
    CloseHandle(done);
    return 0;
}

bool contains(const std::shared_ptr<const je::VtScreen>& screen, const QString& value) {
    if (!screen) {
        return false;
    }
    for (int i = screen->historySize(); i < screen->lineCount(); ++i) {
        if (screen->lineText(i).contains(value)) {
            return true;
        }
    }
    return false;
}

DWORD recordedPid(const QString& path) {
    QFile pid(path);
    return pid.open(QIODevice::ReadOnly) ? pid.readAll().toULong() : 0;
}

}  // namespace

class TestPtyProcess : public QObject {
    Q_OBJECT

private slots:
    void launchErrorsReturnThroughTheEventLoop() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        je::PtyProcess terminal;
        QSignalSpy finished(&terminal, &je::PtyProcess::finished);
        QSignalSpy failed(&terminal, &je::PtyProcess::startFailed);
        QString error;
        QVERIFY2(terminal.start(QStringList{dir.filePath("missing.exe")}, dir.path(), QProcessEnvironment::systemEnvironment(),
                                kColumns, kRows, &error), qPrintable(error));
        QVERIFY(terminal.isRunning());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toInt(), -1);
        QCOMPARE(failed.size(), 1);
        QVERIFY(failed.first().first().toString().contains("missing.exe"));
        QVERIFY(!terminal.isRunning());
    }

    void resizeAndUtf8InputReachTheConsole() {
        je::PtyProcess terminal;
        QSignalSpy done(&terminal, &je::PtyProcess::finished);
        std::shared_ptr<const je::VtScreen> frame;
        connect(&terminal, &je::PtyProcess::screenChanged, this, [&](const auto& screen) { frame = screen; });
        const QStringList command{QCoreApplication::applicationFilePath(), "--reply"};
        QVERIFY(terminal.start(command, {}, QProcessEnvironment::systemEnvironment(), kColumns, kRows, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(contains(frame, "READY"), kTimeoutMs);
        QVERIFY(!terminal.start(command, {}, QProcessEnvironment::systemEnvironment(), kColumns, kRows, nullptr));
        const auto before = frame;
        terminal.resize(91, 29);
        terminal.resize(kResizedColumns, kResizedRows);
        QTRY_VERIFY_WITH_TIMEOUT(frame->columns() == kResizedColumns && frame->rows() == kResizedRows, kTimeoutMs);
        QVERIFY(terminal.write(QStringLiteral("雪\r").toUtf8()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), 0);
        QVERIFY(contains(frame, QStringLiteral("GOT-雪-97x31")));
        QCOMPARE(before->columns(), kColumns);
        QCOMPARE(before->rows(), kRows);
        QVERIFY(!terminal.write("late"));
    }

    void redirectedHostHandlesDoNotLeakIntoThePseudoconsole() {
        // 啟動器可能只提供管線。讓子測試在這個環境中實際讀寫與調整 ConPTY 大小。
        // A launcher may only provide pipes. Exercise actual ConPTY I/O and resizing in that environment.
        QProcess host;
        host.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->flags |= CREATE_NO_WINDOW;
        });
        host.start(QCoreApplication::applicationFilePath(), {"resizeAndUtf8InputReachTheConsole"});
        QVERIFY2(host.waitForFinished(3 * kTimeoutMs), qPrintable(host.errorString()));
        QCOMPARE(host.exitStatus(), QProcess::NormalExit);
        QVERIFY2(host.exitCode() == 0, host.readAllStandardOutput().constData());
    }

    void outputDrainsWhileTheReceiverIsBusy() {
        je::PtyProcess terminal;
        const QString name = QUuid::createUuid().toString(QUuid::WithoutBraces);
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, name.toStdWString().c_str());
        QVERIFY(done);
        std::shared_ptr<const je::VtScreen> frame;
        int seen = 0;
        connect(&terminal, &je::PtyProcess::screenChanged, this, [&](const auto& screen) {
            ++seen;
            frame = screen;
        });
        QSignalSpy finished(&terminal, &je::PtyProcess::finished);
        const QStringList command{QCoreApplication::applicationFilePath(), "--burst", name, "FINAL-MARKER"};
        QVERIFY(terminal.start(command, {}, QProcessEnvironment::systemEnvironment(), kColumns, kRows, nullptr));
        // 故意不處理主執行緒的事件，背景讀取仍須排空整個輸出管道。
        // Deliberately withhold UI events. The worker must still drain the entire output pipe.
        const DWORD result = WaitForSingleObject(done, kTimeoutMs);
        CloseHandle(done);
        QCOMPARE(result, static_cast<DWORD>(WAIT_OBJECT_0));
        QCOMPARE(seen, 0);
        QCoreApplication::sendPostedEvents();
        QVERIFY(seen <= 1);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toInt(), 0);
        QVERIFY(contains(frame, "FINAL-MARKER"));
        QVERIFY(frame->historySize() <= je::VtScreen::kDefaultScrollback);
    }

    void restartingDoesNotDeliverRetiredFrames() {
        je::PtyProcess terminal;
        const QString name = QUuid::createUuid().toString(QUuid::WithoutBraces);
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, name.toStdWString().c_str());
        QVERIFY(done);
        QSignalSpy finished(&terminal, &je::PtyProcess::finished);
        const auto env = QProcessEnvironment::systemEnvironment();
        const auto program = QCoreApplication::applicationFilePath();
        QVERIFY(terminal.start(QStringList{program, "--burst", name, "RETIRED"}, {}, env, kColumns, kRows, nullptr));
        const DWORD result = WaitForSingleObject(done, kTimeoutMs);
        CloseHandle(done);
        QCOMPARE(result, static_cast<DWORD>(WAIT_OBJECT_0));
        terminal.terminate();
        terminal.terminate();
        bool sawRetired = false;
        std::shared_ptr<const je::VtScreen> frame;
        connect(&terminal, &je::PtyProcess::screenChanged, this, [&](const auto& screen) {
            sawRetired |= contains(screen, "RETIRED");
            frame = screen;
        });
        QVERIFY(terminal.start(QStringList{program, "--reply"}, {}, env, kColumns, kRows, nullptr));
        QVERIFY(terminal.write("new\r"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toInt(), 0);
        QVERIFY(!sawRetired);
        QVERIFY(contains(frame, "GOT-new-"));
    }

    void failedLaunchCanBeRetriedFromTheFailureHandler() {
        QTemporaryDir dir;
        je::PtyProcess terminal;
        QSignalSpy done(&terminal, &je::PtyProcess::finished);
        const auto env = QProcessEnvironment::systemEnvironment();
        const auto program = QCoreApplication::applicationFilePath();
        connect(&terminal, &je::PtyProcess::startFailed, this, [&] {
            QVERIFY(terminal.start(QStringList{program, "--reply"}, dir.path(), env, kColumns, kRows, nullptr));
            QVERIFY(terminal.write("again\r"));
        }, Qt::SingleShotConnection);
        QVERIFY(terminal.start(QStringList{dir.filePath("missing.exe")}, dir.path(), env, kColumns, kRows, nullptr));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), 0);
        QVERIFY(!terminal.isRunning());
    }

    void applicationExitReapsAnActiveSession() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto pidFile = dir.filePath("id");
        const auto release = QUuid::createUuid().toString(QUuid::WithoutBraces);
        HANDLE signal = CreateEventW(nullptr, TRUE, TRUE, release.toStdWString().c_str());
        QVERIFY(signal);
        QProcess host;
        host.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->flags |= CREATE_NO_WINDOW;
        });
        host.start(QCoreApplication::applicationFilePath(), {"--host", release, pidFile});
        const bool stopped = host.waitForFinished(2 * kTimeoutMs);
        CloseHandle(signal);
        QVERIFY2(stopped, qPrintable(host.errorString()));
        QCOMPARE(host.exitStatus(), QProcess::NormalExit);
        QCOMPARE(host.exitCode(), 0);
        const DWORD pid = recordedPid(pidFile);
        QVERIFY(pid);
        HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (process) {
            const DWORD state = WaitForSingleObject(process, 0);
            CloseHandle(process);
            QCOMPARE(state, static_cast<DWORD>(WAIT_OBJECT_0));
        } else {
            const DWORD error = GetLastError();
            QCOMPARE(error, static_cast<DWORD>(ERROR_INVALID_PARAMETER));
        }
    }

    void shutdownAllowsTheCallerToReleaseTheChild() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto pidFile = dir.filePath("id");
        const auto release = QUuid::createUuid().toString(QUuid::WithoutBraces);
        HANDLE signal = CreateEventW(nullptr, TRUE, FALSE, release.toStdWString().c_str());
        QVERIFY(signal);
        je::PtyProcess terminal;
        const QStringList command{QCoreApplication::applicationFilePath(), "--child", release, pidFile};
        QString error;
        QVERIFY2(terminal.start(command, dir.path(), QProcessEnvironment::systemEnvironment(), kColumns, kRows, &error),
                 qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(recordedPid(pidFile) != 0, kTimeoutMs);
        HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, recordedPid(pidFile));
        QVERIFY(process);
        QVERIFY(terminal.write(QByteArray(je::PtyProcess::kInputLimit, 'x')));
        QElapsedTimer elapsed;
        elapsed.start();
        terminal.terminate();
        const auto micros = elapsed.nsecsElapsed() / 1000;
        SetEvent(signal);
        QVERIFY(!terminal.isRunning());
        const DWORD result = WaitForSingleObject(process, kTimeoutMs);
        DWORD code = 0;
        const BOOL read = GetExitCodeProcess(process, &code);
        CloseHandle(process);
        CloseHandle(signal);
        qInfo() << "terminate() us" << micros << "child exit code" << code;
        QVERIFY(read);
        QCOMPARE(result, static_cast<DWORD>(WAIT_OBJECT_0));
        QCOMPARE(code, static_cast<DWORD>(kReleased));
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == "--child") {
        return child(app.arguments());
    }
    if (app.arguments().value(1) == "--host") {
        const auto pid = app.arguments().at(3);
        auto* terminal = new je::PtyProcess(&app);
        const QStringList command{app.applicationFilePath(), "--child", app.arguments().at(2), pid};
        if (!terminal->start(command, {}, QProcessEnvironment::systemEnvironment(), kColumns, kRows, nullptr)) {
            return 12;
        }
        return QTest::qWaitFor([&] { return recordedPid(pid) != 0; }, kTimeoutMs) ? 0 : 13;
    }
    if (app.arguments().value(1) == "--reply") {
        return respondToResize();
    }
    if (app.arguments().value(1) == "--burst") {
        return burst(app.arguments().at(2), app.arguments().at(3));
    }
    TestPtyProcess test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_pty_process.moc"
