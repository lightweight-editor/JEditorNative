#include "core/PtyProcess.h"

#include <QCoreApplication>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

#ifdef Q_OS_WIN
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

#else

#include <QDeadlineTimer>
#include <QFile>
#include <QThread>

#include <cerrno>
#include <csignal>
#include <cstdio>

#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace {

constexpr int kCloseGraceMs = 1500;
constexpr int kTimeoutMs = 15000;
constexpr int kPollStepMs = 10;
constexpr int kColumns = 80;
constexpr int kResizedColumns = 97;
constexpr int kResizedRows = 31;
constexpr int kBurstBlocks = 10;
constexpr int kLinesPerBlock = 256;
constexpr int kRows = 24;
constexpr int kReleased = 41;
constexpr int kCallerWasBlocked = 42;
constexpr int kLineBytes = 128;
volatile std::sig_atomic_t hungUp = 0;

void onHangUp(int) {
    hungUp = 1;
}

bool writeFile(const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 等檔案出現，期間不處理任何事件 / Wait for a file without processing any events.
bool waitForFile(const QString& path, int timeoutMs) {
    const QDeadlineTimer deadline(timeoutMs);
    while (!QFile::exists(path)) {
        if (deadline.hasExpired()) {
            return false;
        }
        QThread::msleep(kPollStepMs);
    }
    return true;
}

// 收到 SIGHUP（終端機關閉）後，等呼叫端放行才結束，並把結果寫進檔案。
// After SIGHUP (the terminal closed), exit only once the caller releases it, and record the outcome in a file.
int child(const QStringList& args) {
    struct sigaction action {};
    action.sa_handler = onHangUp;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGHUP, &action, nullptr) != 0) {
        return 2;
    }
    if (!writeFile(args.at(3), QByteArray::number(static_cast<qint64>(getpid())))) {
        return 3;
    }
    const QDeadlineTimer deadline(kTimeoutMs);
    while (hungUp == 0 && !deadline.hasExpired()) {
        QThread::msleep(kPollStepMs);
    }
    if (hungUp == 0) {
        return 4;
    }
    const int code = waitForFile(args.at(2), kCloseGraceMs) ? kReleased : kCallerWasBlocked;
    writeFile(args.at(4), QByteArray::number(code));
    return code;
}

bool print(const QByteArray& text) {
    qsizetype at = 0;
    while (at < text.size()) {
        const ssize_t written = ::write(STDOUT_FILENO, text.constData() + at, static_cast<size_t>(text.size() - at));
        if (written <= 0) {
            return false;
        }
        at += written;
    }
    return true;
}

int respondToResize() {
    if (!print("READY\r\n")) {
        return 5;
    }
    char input[kLineBytes]{};
    if (std::fgets(input, sizeof(input), stdin) == nullptr) {
        return 6;
    }
    winsize size{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0) {
        return 7;
    }
    const QString line = QString::fromUtf8(input).trimmed();
    const auto value = QStringLiteral("GOT-%1-%2x%3\r\n").arg(line).arg(size.ws_col).arg(size.ws_row);
    return print(value.toUtf8()) ? 0 : 8;
}

int burst(const QString& donePath, const QString& marker) {
    const QByteArray block = QByteArray("1234567890123456789012345678901234567890\r\n").repeated(kLinesPerBlock);
    for (int i = 0; i < kBurstBlocks; ++i) {
        if (!print(block)) {
            return 10;
        }
    }
    if (!print(marker.toUtf8() + "\r\n")) {
        return 11;
    }
    return writeFile(donePath, "done") ? 0 : 9;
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

qint64 recordedPid(const QString& path) {
    return readFile(path).toLongLong();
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
        QVERIFY2(terminal.start(QStringList{dir.filePath("missing")}, dir.path(), QProcessEnvironment::systemEnvironment(),
                                kColumns, kRows, &error), qPrintable(error));
        QVERIFY(terminal.isRunning());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toInt(), -1);
        QCOMPARE(failed.size(), 1);
        QVERIFY(failed.first().first().toString().contains("missing"));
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

    void redirectedHostHandlesDoNotLeakIntoTheTerminal() {
        // 啟動器可能只提供管線；子測試仍要拿到真正的終端機 / A launcher may provide only pipes; the child still gets a real terminal.
        QProcess host;
        host.start(QCoreApplication::applicationFilePath(), {"resizeAndUtf8InputReachTheConsole"});
        QVERIFY2(host.waitForFinished(3 * kTimeoutMs), qPrintable(host.errorString()));
        QCOMPARE(host.exitStatus(), QProcess::NormalExit);
        QVERIFY2(host.exitCode() == 0, host.readAllStandardOutput().constData());
    }

    void outputDrainsWhileTheReceiverIsBusy() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        je::PtyProcess terminal;
        const QString donePath = dir.filePath("done");
        std::shared_ptr<const je::VtScreen> frame;
        int seen = 0;
        connect(&terminal, &je::PtyProcess::screenChanged, this, [&](const auto& screen) {
            ++seen;
            frame = screen;
        });
        QSignalSpy finished(&terminal, &je::PtyProcess::finished);
        const QStringList command{QCoreApplication::applicationFilePath(), "--burst", donePath, "FINAL-MARKER"};
        QVERIFY(terminal.start(command, {}, QProcessEnvironment::systemEnvironment(), kColumns, kRows, nullptr));
        // 故意不處理主執行緒的事件，背景讀取仍須排空整個輸出 / Deliberately withhold UI events; the worker must still drain everything.
        QVERIFY(waitForFile(donePath, kTimeoutMs));
        QCOMPARE(seen, 0);
        QCoreApplication::sendPostedEvents();
        QVERIFY(seen <= 1);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toInt(), 0);
        QVERIFY(contains(frame, "FINAL-MARKER"));
        QVERIFY(frame->historySize() <= je::VtScreen::kDefaultScrollback);
    }

    void restartingDoesNotDeliverRetiredFrames() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        je::PtyProcess terminal;
        const QString donePath = dir.filePath("done");
        QSignalSpy finished(&terminal, &je::PtyProcess::finished);
        const auto env = QProcessEnvironment::systemEnvironment();
        const auto program = QCoreApplication::applicationFilePath();
        QVERIFY(terminal.start(QStringList{program, "--burst", donePath, "RETIRED"}, {}, env, kColumns, kRows, nullptr));
        QVERIFY(waitForFile(donePath, kTimeoutMs));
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
        QVERIFY(terminal.start(QStringList{dir.filePath("missing")}, dir.path(), env, kColumns, kRows, nullptr));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), 0);
        QVERIFY(!terminal.isRunning());
    }

    void theDefaultShellStartsAndExits() {
        je::PtyProcess terminal;
        QSignalSpy done(&terminal, &je::PtyProcess::finished);
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("SHELL", "/bin/sh");
        QVERIFY(terminal.start(std::nullopt, {}, env, kColumns, kRows, nullptr));
        QVERIFY(terminal.write("exit 7\n"));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), 7);
    }

    void applicationExitReapsAnActiveSession() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto pidFile = dir.filePath("id");
        const auto release = dir.filePath("release");
        QVERIFY(writeFile(release, "go"));
        QProcess host;
        host.start(QCoreApplication::applicationFilePath(), {"--host", release, pidFile, dir.filePath("result")});
        QVERIFY2(host.waitForFinished(2 * kTimeoutMs), qPrintable(host.errorString()));
        QCOMPARE(host.exitStatus(), QProcess::NormalExit);
        QCOMPARE(host.exitCode(), 0);
        const qint64 pid = recordedPid(pidFile);
        QVERIFY(pid > 0);
        const int alive = ::kill(static_cast<pid_t>(pid), 0);
        const int error = errno;
        QCOMPARE(alive, -1);
        QCOMPARE(error, ESRCH);
    }

    void shutdownAllowsTheCallerToReleaseTheChild() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto pidFile = dir.filePath("id");
        const auto release = dir.filePath("release");
        const auto result = dir.filePath("result");
        je::PtyProcess terminal;
        const QStringList command{QCoreApplication::applicationFilePath(), "--child", release, pidFile, result};
        QString error;
        QVERIFY2(terminal.start(command, dir.path(), QProcessEnvironment::systemEnvironment(), kColumns, kRows, &error),
                 qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(recordedPid(pidFile) != 0, kTimeoutMs);
        QVERIFY(terminal.write(QByteArray(je::PtyProcess::kInputLimit, 'x')));
        QElapsedTimer elapsed;
        elapsed.start();
        terminal.terminate();
        const auto micros = elapsed.nsecsElapsed() / 1000;
        QVERIFY(writeFile(release, "go"));
        QVERIFY(!terminal.isRunning());
        QTRY_COMPARE_WITH_TIMEOUT(readFile(result), QByteArray::number(kReleased), kTimeoutMs);
        qInfo() << "terminate() us" << micros;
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
        const QStringList command{app.applicationFilePath(), "--child", app.arguments().at(2), pid, app.arguments().at(4)};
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

#endif

#include "test_pty_process.moc"
