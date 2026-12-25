#include "core/PtyProcess.h"

#include <QApplicationStatic>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
// windows.h 的 min/max 巨集會蓋掉 std::max / windows.h's min/max macros would break std::max.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <QDeadlineTimer>
#include <QFile>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/syscall.h>
#endif
#ifdef Q_OS_MACOS
#include <sys/select.h>
#endif
#endif

namespace je {

QString windowsCommandLine(const QStringList& arguments) {
    QStringList quoted;
    for (const QString& argument : arguments) {
        if (!argument.isEmpty() && !argument.contains(u' ') && !argument.contains(u'\t') && !argument.contains(u'"')) {
            quoted.append(argument);
            continue;
        }
        // 引號前的反斜線要加倍再加一個；結尾的反斜線加倍，免得吃掉收尾的引號
        // Backslashes before a quote are doubled plus one; trailing ones are doubled so they do not
        // swallow the closing quote.
        QString result = QStringLiteral("\"");
        int backslashes = 0;
        for (const QChar ch : argument) {
            if (ch == u'\\') {
                ++backslashes;
                continue;
            }
            if (ch == u'"') {
                result += QString(backslashes * 2 + 1, u'\\');
            } else {
                result += QString(backslashes, u'\\');
            }
            backslashes = 0;
            result += ch;
        }
        result += QString(backslashes * 2, u'\\');
        result += u'"';
        quoted.append(result);
    }
    return quoted.join(u' ');
}

PtyProcess::PtyProcess(QObject* parent) : QObject(parent) {}

PtyProcess::~PtyProcess() {
    terminate();
}

#ifdef Q_OS_WIN

namespace {

constexpr DWORD kReadBufferSize = 16 * 1024;
constexpr int kFrameIntervalMs = 16;
constexpr int kMaximumColumns = 1024;
constexpr int kMaximumRows = 512;
constexpr int kMaximumPendingWrites = 4096;
constexpr DWORD kStopWaitMs = 2000;
constexpr UINT kTerminatedExitCode = 1;

QString resolveProgram(const QString& program, const QProcessEnvironment& environment) {
    if (QFileInfo(program).isAbsolute()) {
        return program;
    }
    // 依子程序自己的 PATH 找程式，而不是編輯器的 PATH（虛擬環境放在最前面）
    // Look the program up on the child's own PATH, not the editor's, so an activated venv wins.
    const QStringList paths = environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    const QString found = QStandardPaths::findExecutable(program, paths);
    return found.isEmpty() ? QStandardPaths::findExecutable(program) : found;
}

std::wstring environmentBlock(const QProcessEnvironment& environment) {
    QStringList entries = environment.toStringList();
    // Windows 要求環境區塊依名稱排序（不分大小寫）/ Windows wants the block sorted by name, case-insensitively.
    std::sort(entries.begin(), entries.end(),
              [](const QString& left, const QString& right) { return left.compare(right, Qt::CaseInsensitive) < 0; });
    std::wstring block;
    for (const QString& entry : entries) {
        block += entry.toStdWString();
        block += L'\0';
    }
    block += L'\0';
    return block;
}

struct Handle {
    explicit Handle(HANDLE handle = nullptr) : value(handle) {}
    ~Handle() {
        if (value && value != INVALID_HANDLE_VALUE) {
            CloseHandle(value);
        }
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE value;
};

struct Launch {
    QStringList command;
    QString directory;
    QProcessEnvironment environment;
};

COORD gridSize(int columns, int rows) {
    return {static_cast<SHORT>(std::clamp(columns, 1, kMaximumColumns)),
            static_cast<SHORT>(std::clamp(rows, 1, kMaximumRows))};
}

class Console {
public:
    ~Console() { close(); }

    bool create(COORD size) {
        Handle inputRead;
        Handle outputWrite;
        if (!CreatePipe(&inputRead.value, &input_.value, nullptr, 0)
            || !CreatePipe(&output_.value, &outputWrite.value, nullptr, 0)) {
            return false;
        }
        return SUCCEEDED(CreatePseudoConsole(size, inputRead.value, outputWrite.value, 0, &console_));
    }

    DWORD spawn(const Launch& launch, const QString& path) {
        SIZE_T attributeSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
        std::vector<char> attributes(attributeSize);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        // 明確留下三個空控點，避免從啟動編輯器的測試器或管線複製標準輸入輸出。
        // Leave all three handles explicitly null so ConPTY supplies them even with a redirected host.
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeSize)) {
            return GetLastError();
        }
        const BOOL attached = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                                        console_, sizeof(HPCON), nullptr, nullptr);
        const DWORD error = attached ? launchChild(launch, path, startup) : GetLastError();
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        return error;
    }

    void resize(COORD size) { ResizePseudoConsole(console_, size); }
    void close() {
        if (console_) {
            ClosePseudoConsole(std::exchange(console_, nullptr));
        }
    }
    HANDLE process() const { return process_.value; }
    HANDLE output() const { return output_.value; }
    HANDLE input() const { return input_.value; }

private:
    DWORD launchChild(const Launch& launch, const QString& path, STARTUPINFOEXW& startup) {
        const std::wstring program = QDir::toNativeSeparators(path).toStdWString();
        const std::wstring directory = QDir::toNativeSeparators(launch.directory).toStdWString();
        std::wstring command = windowsCommandLine(launch.command).toStdWString();
        std::wstring block = environmentBlock(launch.environment);
        PROCESS_INFORMATION info{};
        // 使用虛擬終端機自己的標準控點，程式才會保留色彩及游標控制。
        // Keep the console's own standard handles so programs retain colours and cursor control.
        if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE,
                            EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, block.data(),
                            directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &info)) {
            return GetLastError();
        }
        CloseHandle(info.hThread);
        process_.value = info.hProcess;
        return ERROR_SUCCESS;
    }

    HPCON console_ = nullptr;
    Handle process_;
    Handle input_;
    Handle output_;
};

class InputQueue {
public:
    bool push(const QByteArray& bytes) {
        if (bytes.isEmpty()) {
            return true;
        }
        std::lock_guard lock(mutex_);
        if (stopped_ || bytes.size() > PtyProcess::kInputLimit - size_ || pending_.size() >= kMaximumPendingWrites) {
            return false;
        }
        pending_.append(bytes);
        size_ += bytes.size();
        ready_.notify_one();
        return true;
    }

    void stop() {
        std::lock_guard lock(mutex_);
        stopped_ = true;
        ready_.notify_one();
    }

    void pump(HANDLE input) {
        for (;;) {
            QByteArray bytes;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [this] { return stopped_ || !pending_.isEmpty(); });
                if (stopped_) {
                    return;
                }
                bytes = pending_.takeFirst();
                size_ -= bytes.size();
            }
            DWORD at = 0;
            while (at < static_cast<DWORD>(bytes.size())) {
                DWORD written = 0;
                if (!WriteFile(input, bytes.constData() + at, static_cast<DWORD>(bytes.size()) - at, &written, nullptr)
                    || written == 0) {
                    stop();
                    return;
                }
                at += written;
            }
        }
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_;
    QList<QByteArray> pending_;
    qsizetype size_ = 0;
    bool stopped_ = false;
};

}  // namespace

class PtySession final : public QThread {
    Q_OBJECT

public:
    PtySession(Launch launch, COORD size) : launch_(std::move(launch)), size_(size) {
        setObjectName(QStringLiteral("ConPTY"));
    }

    void stop() {
        stopping_.store(true);
        SetEvent(stop_.value);
    }

    bool write(const QByteArray& bytes) { return input_.push(bytes); }

    void resize(COORD size) {
        {
            std::lock_guard lock(sizeMutex_);
            size_ = size;
        }
        SetEvent(resized_.value);
    }

    int exitCode() const { return exitCode_; }
    QString launchError() const { return error_; }
    qint64 processId() const { return processId_.load(); }

signals:
    void frameReady(const std::shared_ptr<const VtScreen>& screen, DirtyRegion dirty);

protected:
    void run() override {
        if (stopping_.load()) {
            return;
        }
        Console console;
        const COORD size = requestedSize();
        if (!startConsole(console, size)) {
            return;
        }
        processId_.store(GetProcessId(console.process()));
        screen_ = std::make_unique<VtScreen>(size.X, size.Y);
        // ConPTY 兩端都可能阻塞。寫入期間仍要能讀取輸出、處理調整大小與關閉。
        // Either ConPTY pipe can block. Input must not prevent output, resize or shutdown.
        std::thread reader([this, &console] { read(console.output()); });
        std::thread writer([this, &console] { input_.pump(console.input()); });
        waitForChanges(console);
        processId_.store(0);
        input_.stop();
        CancelSynchronousIo(writer.native_handle());
        // 關閉時仍可能送出最後的輸出，讀取端要等到 EOF 才能結束。
        // Keep draining until EOF. The console can send final output during shutdown.
        console.close();
        if (WaitForSingleObject(console.process(), kStopWaitMs) == WAIT_TIMEOUT) {
            TerminateProcess(console.process(), kTerminatedExitCode);
        }
        reader.join();
        writer.join();
        if (!stopping_.load()) {
            publish();
        }
        DWORD code = 0;
        if (GetExitCodeProcess(console.process(), &code)) {
            exitCode_ = static_cast<int>(code);
        }
    }

private:
    bool startConsole(Console& console, COORD size) {
        if (launch_.command.isEmpty()) {
            QString shell = QStandardPaths::findExecutable(QStringLiteral("pwsh.exe"));
            if (shell.isEmpty()) {
                shell = QStringLiteral("powershell.exe");
            }
            launch_.command = {shell, QStringLiteral("-NoLogo")};
        }
        const QString path = resolveProgram(launch_.command.first(), launch_.environment);
        if (stopping_.load()) {
            return false;
        }
        if (!stop_.value || !resized_.value || !frame_.value || !console.create(size)) {
            error_ = PtyProcess::tr("Could not create a pseudo console");
            return false;
        }
        if (stopping_.load()) {
            return false;
        }
        const DWORD error = path.isEmpty() ? ERROR_FILE_NOT_FOUND : console.spawn(launch_, path);
        if (error != ERROR_SUCCESS) {
            error_ = PtyProcess::tr("Could not start %1 (error %2)").arg(launch_.command.first()).arg(error);
            return false;
        }
        return true;
    }

    COORD requestedSize() {
        std::lock_guard lock(sizeMutex_);
        return size_;
    }

    void waitForChanges(Console& console) {
        enum Event : DWORD { Stop, Exited, Resize, Render };
        const HANDLE handles[]{stop_.value, console.process(), resized_.value, frame_.value};
        for (;;) {
            const DWORD change = WaitForMultipleObjects(static_cast<DWORD>(std::size(handles)), handles, FALSE, INFINITE);
            if (change == WAIT_OBJECT_0 + Resize) {
                const COORD size = requestedSize();
                {
                    std::lock_guard lock(screenMutex_);
                    screen_->resize(size.X, size.Y);
                    scheduleFrame();
                }
                console.resize(size);
            } else if (change == WAIT_OBJECT_0 + Render) {
                publish();
            } else {
                return;
            }
        }
    }

    void read(HANDLE pipe) {
        std::vector<char> buffer(kReadBufferSize);
        DWORD bytes = 0;
        QStringDecoder decoder(QStringDecoder::Utf8);
        while (ReadFile(pipe, buffer.data(), kReadBufferSize, &bytes, nullptr) && bytes > 0) {
            if (stopping_.load()) {
                continue;
            }
            const QString text = decoder.decode(QByteArrayView(buffer.data(), static_cast<qsizetype>(bytes)));
            std::lock_guard lock(screenMutex_);
            screen_->feed(text);
            input_.push(screen_->takeReplies().toUtf8());
            scheduleFrame();
        }
    }

    void scheduleFrame() {
        // 介面接收到通知才計時，介面忙碌時最多只排一個事件，避免輸出堆積。
        // Start the timer on the UI side so a busy UI never queues an unbounded stream of frames.
        if (!std::exchange(dirty_, true)) {
            QTimer::singleShot(kFrameIntervalMs, this, [this] { SetEvent(frame_.value); });
        }
    }

    void publish() {
        std::lock_guard lock(screenMutex_);
        if (!std::exchange(dirty_, false)) {
            return;
        }
        auto snapshot = std::make_shared<const VtScreen>(*screen_);
        emit frameReady(snapshot, screen_->takeDirty());
    }

    Launch launch_;
    COORD size_;
    std::mutex sizeMutex_;
    std::atomic_bool stopping_ = false;
    /// 執行期間才有；結束後編號可能給別的程式用 / Set only while it runs, since the number may go to another program afterwards.
    std::atomic<qint64> processId_ = 0;
    Handle stop_{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle resized_{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle frame_{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    InputQueue input_;
    std::mutex screenMutex_;
    std::unique_ptr<VtScreen> screen_;
    bool dirty_ = false;
    QString error_;
    int exitCode_ = -1;
};

#else

namespace {

constexpr qsizetype kReadBufferSize = 16 * 1024;
// 每次喚醒最多讀這麼多塊，持續輸出時仍能處理調整大小與關閉。
// At most this many reads per wake-up, so a constant stream cannot starve resizing or shutdown.
constexpr int kReadsPerWake = 16;
constexpr int kFrameIntervalMs = 16;
constexpr int kMaximumColumns = 1024;
constexpr int kMaximumRows = 512;
constexpr int kMaximumPendingWrites = 4096;
constexpr int kStopWaitMs = 2000;
// 子程序結束後等最後輸出的上限（孫程序可能仍開著終端機）/ How long final output is awaited after the exit
// (a grandchild may still hold the terminal open).
constexpr int kFinalDrainMs = 500;
// 沒有 pidfd 時定期確認子程序是否結束 / Without a pidfd, the child's exit is checked this often.
constexpr int kExitPollMs = 100;
constexpr int kReapStepMs = 10;
constexpr int kWakeBytes = 64;
// 殼層慣例：被訊號結束時回報 128 加訊號編號 / Shell convention: a death by signal reports 128 plus the signal.
constexpr int kSignalExitBase = 128;
constexpr int kExecFailedExitCode = 127;
constexpr char kDefaultTerminalType[] = "xterm-256color";

QString resolveProgram(const QString& program, const QProcessEnvironment& environment) {
    if (QFileInfo(program).isAbsolute()) {
        return program;
    }
    // 依子程序自己的 PATH 找程式，而不是編輯器的 PATH（虛擬環境放在最前面）
    // Look the program up on the child's own PATH, not the editor's, so an activated venv wins.
    const QStringList paths = environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    const QString found = QStandardPaths::findExecutable(program, paths);
    return found.isEmpty() ? QStandardPaths::findExecutable(program) : found;
}

// 使用者的登入殼層；沒有時用系統預設的殼層（macOS 是 zsh），再不行用 /bin/sh。
// The user's login shell; otherwise the system's default shell (zsh on macOS), and /bin/sh as the last resort.
QString defaultShell(const QProcessEnvironment& environment) {
    const QString shell = environment.value(QStringLiteral("SHELL"), qEnvironmentVariable("SHELL"));
#ifdef Q_OS_MACOS
    const QStringList candidates{shell, QStringLiteral("/bin/zsh"), QStringLiteral("/bin/bash")};
#else
    const QStringList candidates{shell, QStringLiteral("/bin/bash")};
#endif
    for (const QString& candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isAbsolute() && info.isFile() && info.isExecutable()) {
            return candidate;
        }
    }
    return QStringLiteral("/bin/sh");
}

struct Launch {
    QStringList command;
    QString directory;
    QProcessEnvironment environment;
};

struct GridSize {
    unsigned short columns;
    unsigned short rows;
};

GridSize gridSize(int columns, int rows) {
    return {static_cast<unsigned short>(std::clamp(columns, 1, kMaximumColumns)),
            static_cast<unsigned short>(std::clamp(rows, 1, kMaximumRows))};
}

winsize windowSize(GridSize size) {
    winsize result{};
    result.ws_col = size.columns;
    result.ws_row = size.rows;
    return result;
}

// 擁有一個檔案描述元 / Owns one file descriptor.
struct Fd {
    explicit Fd(int fd = -1) : value(fd) {}
    ~Fd() { reset(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    void reset(int fd = -1) {
        if (value >= 0) {
            ::close(value);
        }
        value = fd;
    }
    int value;
};

bool setFlags(int fd, bool nonBlocking) {
    const int descriptorFlags = ::fcntl(fd, F_GETFD);
    if (descriptorFlags < 0 || ::fcntl(fd, F_SETFD, descriptorFlags | FD_CLOEXEC) < 0) {
        return false;
    }
    const int statusFlags = nonBlocking ? ::fcntl(fd, F_GETFL) : 0;
    return !nonBlocking || (statusFlags >= 0 && ::fcntl(fd, F_SETFL, statusFlags | O_NONBLOCK) >= 0);
}

// 兩端都在 exec 時關閉，同時啟動的其他子程序不會繼承它們。
// Both ends close on exec, so children started at the same time never inherit them.
bool makePipe(Fd& readEnd, Fd& writeEnd, bool nonBlocking) {
    int fds[2] = {-1, -1};
#ifdef Q_OS_LINUX
    if (::pipe2(fds, O_CLOEXEC | (nonBlocking ? O_NONBLOCK : 0)) != 0) {
        return false;
    }
    readEnd.reset(fds[0]);
    writeEnd.reset(fds[1]);
    return true;
#else
    if (::pipe(fds) != 0) {
        return false;
    }
    readEnd.reset(fds[0]);
    writeEnd.reset(fds[1]);
    return setFlags(fds[0], nonBlocking) && setFlags(fds[1], nonBlocking);
#endif
}

QByteArray slaveName(int master) {
#ifdef Q_OS_LINUX
    constexpr int kSlaveNameBytes = 128;
    std::array<char, kSlaveNameBytes> name{};
    return ::ptsname_r(master, name.data(), name.size()) == 0 ? QByteArray(name.data()) : QByteArray();
#else
    // ptsname 用共用的緩衝區 / ptsname shares one static buffer.
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    const char* name = ::ptsname(master);
    return name != nullptr ? QByteArray(name) : QByteArray();
#endif
}

// fork 之後不能配置記憶體，exec 要的字串都先備妥 / Nothing may allocate after fork, so exec's strings are ready first.
class CStrings {
public:
    explicit CStrings(const QStringList& values) {
        for (const QString& value : values) {
            storage_.push_back(value.toLocal8Bit());
        }
        for (QByteArray& value : storage_) {
            pointers_.push_back(value.data());
        }
        pointers_.push_back(nullptr);
    }
    char* const* data() const { return pointers_.data(); }

private:
    std::vector<QByteArray> storage_;
    std::vector<char*> pointers_;
};

QStringList childEnvironment(const QProcessEnvironment& environment) {
    QProcessEnvironment result = environment;
    // 從桌面啟動時沒有 TERM；畫面解析器懂 xterm 的控制序列 / A desktop launch has no TERM; the screen parser speaks xterm.
    if (!result.contains(QStringLiteral("TERM"))) {
        result.insert(QStringLiteral("TERM"), QLatin1StringView(kDefaultTerminalType));
    }
    return result.toStringList();
}

[[noreturn]] void failChild(int report) {
    const int error = errno;
    const ssize_t written = ::write(report, &error, sizeof(error));
    Q_UNUSED(written)
    ::_exit(kExecFailedExitCode);
}

// fork 之後只能呼叫非同步訊號安全的函式 / Only async-signal-safe calls are allowed after fork.
[[noreturn]] void runChild(int slave, int report, const char* directory, const char* program, char* const* argv,
                           char* const* envp) {
    ::setsid();
    ::ioctl(slave, TIOCSCTTY, 0);
    ::dup2(slave, STDIN_FILENO);
    ::dup2(slave, STDOUT_FILENO);
    ::dup2(slave, STDERR_FILENO);
    if (slave > STDERR_FILENO) {
        ::close(slave);
    }
    // 編輯器忽略或封鎖的訊號會被繼承，殼層需要預設行為 / Ignored or blocked signals are inherited; shells need the defaults.
    sigset_t none;
    sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    struct sigaction defaults {};
    defaults.sa_handler = SIG_DFL;
    sigemptyset(&defaults.sa_mask);
    for (const int number : {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD}) {
        ::sigaction(number, &defaults, nullptr);
    }
    if (directory != nullptr && ::chdir(directory) != 0) {
        failChild(report);
    }
    ::execve(program, argv, envp);
    failChild(report);
}

class Terminal {
public:
    ~Terminal() { terminate(0); }

    bool create(GridSize size) {
#ifdef Q_OS_LINUX
        master_.reset(::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC));
#else
        master_.reset(::posix_openpt(O_RDWR | O_NOCTTY));
#endif
        if (master_.value < 0 || !setFlags(master_.value, true) || ::grantpt(master_.value) != 0
            || ::unlockpt(master_.value) != 0) {
            return false;
        }
        const QByteArray name = slaveName(master_.value);
        slave_.reset(name.isEmpty() ? -1 : ::open(name.constData(), O_RDWR | O_NOCTTY | O_CLOEXEC));
        const winsize initial = windowSize(size);
        return slave_.value >= 0 && ::ioctl(slave_.value, TIOCSWINSZ, &initial) == 0;
    }

    // 成功時回傳 0，否則回傳 errno / 0 on success, otherwise errno.
    int spawn(const Launch& launch, const QString& path) {
        const QByteArray program = QFile::encodeName(path);
        const QByteArray directory = QFile::encodeName(launch.directory);
        const CStrings arguments(launch.command);
        const CStrings environment(childEnvironment(launch.environment));
        Fd reportRead;
        Fd reportWrite;
        if (!makePipe(reportRead, reportWrite, false)) {
            return errno;
        }
        const pid_t pid = ::fork();
        if (pid < 0) {
            return errno;
        }
        if (pid == 0) {
            runChild(slave_.value, reportWrite.value, directory.isEmpty() ? nullptr : directory.constData(),
                     program.constData(), arguments.data(), environment.data());
        }
        pid_ = pid;
        slave_.reset();
        reportWrite.reset();
        // exec 成功時管道隨之關閉，讀到 0 位元組；失敗時子程序寫回 errno
        // A successful exec closes the pipe (zero bytes); a failure writes errno back.
        int error = 0;
        ssize_t got = 0;
        do {
            got = ::read(reportRead.value, &error, sizeof(error));
        } while (got < 0 && errno == EINTR);
        if (got != static_cast<ssize_t>(sizeof(error))) {
            return 0;
        }
        reap(true);
        return error != 0 ? error : ENOEXEC;
    }

    void resize(GridSize size) {
        const winsize changed = windowSize(size);
        ::ioctl(master_.value, TIOCSWINSZ, &changed);
    }

    void closeMaster() { master_.reset(); }
    int master() const { return master_.value; }
    pid_t pid() const { return pid_; }

    // 子程序已結束（並已回收）時回傳真 / True once the child has exited and been reaped.
    bool reap(bool block) {
        if (pid_ <= 0 || exited_) {
            return true;
        }
        int status = 0;
        pid_t result = 0;
        do {
            result = ::waitpid(pid_, &status, block ? 0 : WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == pid_ || result < 0) {
            exited_ = true;
            status_ = result == pid_ ? std::optional<int>(status) : std::nullopt;
        }
        return exited_;
    }

    // 先送 SIGHUP（如同關閉終端機），逾時才 SIGKILL / SIGHUP first, as closing a terminal does; SIGKILL after the wait.
    void terminate(int waitMs) {
        if (reap(false)) {
            return;
        }
        signalChild(SIGHUP);
        const QDeadlineTimer deadline(waitMs);
        while (!reap(false)) {
            if (deadline.hasExpired()) {
                signalChild(SIGKILL);
                reap(true);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(kReapStepMs));
        }
    }

    int exitCode() const {
        if (!status_) {
            return -1;
        }
        if (WIFEXITED(*status_)) {
            return WEXITSTATUS(*status_);
        }
        return WIFSIGNALED(*status_) ? kSignalExitBase + WTERMSIG(*status_) : -1;
    }

private:
    void signalChild(int number) const {
        // 只在尚未回收時呼叫，pid 不會被重用；子程序領導新的工作階段，群組編號就是它的 pid
        // Called only before the reap, so the pid cannot be reused; the child leads a new session, so its
        // group id is its pid.
        ::kill(-pid_, number);
        ::kill(pid_, number);
    }

    Fd master_;
    Fd slave_;
    pid_t pid_ = -1;
    bool exited_ = false;
    std::optional<int> status_;
};

#ifdef Q_OS_MACOS
constexpr int kMillisecondsPerSecond = 1000;
constexpr int kMicrosecondsPerMillisecond = 1000;

// macOS 的 poll() 不支援終端機這類裝置（man 2 poll 的 BUGS），所以改用 select()；select() 只收得下
// FD_SETSIZE 以下的描述元，超過時才退回 poll()。
// macOS's poll() does not support devices such as terminals (BUGS in man 2 poll), so select() is used instead;
// select() only takes descriptors below FD_SETSIZE, and poll() remains the fallback beyond that.
int waitForEvents(pollfd* fds, int count, int timeoutMs) {
    fd_set readable;
    fd_set writable;
    FD_ZERO(&readable);
    FD_ZERO(&writable);
    int highest = -1;
    for (int i = 0; i < count; ++i) {
        fds[i].revents = 0;
        if (fds[i].fd >= FD_SETSIZE) {
            return ::poll(fds, static_cast<nfds_t>(count), timeoutMs);
        }
        if (fds[i].fd < 0) {
            continue;
        }
        if (fds[i].events & POLLIN) {
            FD_SET(fds[i].fd, &readable);
        }
        if (fds[i].events & POLLOUT) {
            FD_SET(fds[i].fd, &writable);
        }
        highest = std::max(highest, fds[i].fd);
    }
    timeval timeout{};
    timeout.tv_sec = timeoutMs / kMillisecondsPerSecond;
    timeout.tv_usec = static_cast<suseconds_t>((timeoutMs % kMillisecondsPerSecond) * kMicrosecondsPerMillisecond);
    const int ready = ::select(highest + 1, &readable, &writable, nullptr, timeoutMs < 0 ? nullptr : &timeout);
    for (int i = 0; ready > 0 && i < count; ++i) {
        if (fds[i].fd >= 0 && FD_ISSET(fds[i].fd, &readable)) {
            fds[i].revents |= POLLIN;
        }
        if (fds[i].fd >= 0 && FD_ISSET(fds[i].fd, &writable)) {
            fds[i].revents |= POLLOUT;
        }
    }
    return ready;
}
#else
int waitForEvents(pollfd* fds, int count, int timeoutMs) {
    return ::poll(fds, static_cast<nfds_t>(count), timeoutMs);
}
#endif

int openPidFd(pid_t pid) {
#if defined(Q_OS_LINUX) && defined(SYS_pidfd_open)
    return static_cast<int>(::syscall(SYS_pidfd_open, pid, 0));
#else
    Q_UNUSED(pid)
    return -1;
#endif
}

class InputQueue {
public:
    bool push(const QByteArray& bytes) {
        if (bytes.isEmpty()) {
            return true;
        }
        std::lock_guard lock(mutex_);
        if (stopped_ || bytes.size() > PtyProcess::kInputLimit - size_ || pending_.size() >= kMaximumPendingWrites) {
            return false;
        }
        pending_.append(bytes);
        size_ += bytes.size();
        return true;
    }

    void stop() {
        std::lock_guard lock(mutex_);
        stopped_ = true;
        pending_.clear();
        size_ = 0;
    }

    bool pending() {
        std::lock_guard lock(mutex_);
        return !pending_.isEmpty();
    }

    // 主端是非阻塞的：寫到核心緩衝區滿為止，其餘等下一次 POLLOUT。
    // The master is non-blocking: write until the kernel buffer fills and leave the rest for the next POLLOUT.
    void flush(int master) {
        std::lock_guard lock(mutex_);
        while (!pending_.isEmpty()) {
            const QByteArray& front = pending_.constFirst();
            const ssize_t written = ::write(master, front.constData() + offset_, static_cast<size_t>(front.size() - offset_));
            if (written < 0) {
                if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                    stopped_ = true;
                    pending_.clear();
                    size_ = 0;
                    offset_ = 0;
                }
                if (errno != EINTR) {
                    return;
                }
                continue;
            }
            offset_ += written;
            if (offset_ == front.size()) {
                size_ -= front.size();
                pending_.removeFirst();
                offset_ = 0;
            }
        }
    }

private:
    std::mutex mutex_;
    QList<QByteArray> pending_;
    qsizetype size_ = 0;
    qsizetype offset_ = 0;
    bool stopped_ = false;
};

}  // namespace

class PtySession final : public QThread {
    Q_OBJECT

public:
    PtySession(Launch launch, GridSize size) : launch_(std::move(launch)), size_(size) {
        setObjectName(QStringLiteral("PTY"));
        makePipe(wakeRead_, wakeWrite_, true);
    }

    void stop() {
        stopping_.store(true);
        wake();
    }

    bool write(const QByteArray& bytes) {
        if (!input_.push(bytes)) {
            return false;
        }
        wake();
        return true;
    }

    void resize(GridSize size) {
        {
            std::lock_guard lock(sizeMutex_);
            size_ = size;
        }
        resized_.store(true);
        wake();
    }

    int exitCode() const { return exitCode_; }
    QString launchError() const { return error_; }
    qint64 processId() const { return processId_.load(); }

signals:
    void frameReady(const std::shared_ptr<const VtScreen>& screen, DirtyRegion dirty);

protected:
    void run() override {
        if (stopping_.load()) {
            return;
        }
        Terminal terminal;
        const GridSize size = requestedSize();
        if (!startTerminal(terminal, size)) {
            return;
        }
        processId_.store(terminal.pid());
        screen_ = std::make_unique<VtScreen>(size.columns, size.rows);
        const bool exited = waitForChanges(terminal);
        processId_.store(0);
        input_.stop();
        if (exited && !stopping_.load()) {
            drainAfterExit(terminal.master());
        }
        terminal.closeMaster();
        terminal.terminate(kStopWaitMs);
        if (!stopping_.load()) {
            publish();
        }
        exitCode_ = terminal.exitCode();
    }

private:
    enum PollSlot { Wake, Master, Exit, SlotCount };

    bool startTerminal(Terminal& terminal, GridSize size) {
        if (launch_.command.isEmpty()) {
            launch_.command = {defaultShell(launch_.environment)};
        }
        const QString path = resolveProgram(launch_.command.first(), launch_.environment);
        if (stopping_.load()) {
            return false;
        }
        if (wakeRead_.value < 0 || !terminal.create(size)) {
            error_ = PtyProcess::tr("Could not create a pseudo console");
            return false;
        }
        if (stopping_.load()) {
            return false;
        }
        const int error = path.isEmpty() ? ENOENT : terminal.spawn(launch_, path);
        if (error != 0) {
            error_ = PtyProcess::tr("Could not start %1 (error %2)").arg(launch_.command.first()).arg(error);
            return false;
        }
        return true;
    }

    GridSize requestedSize() {
        std::lock_guard lock(sizeMutex_);
        return size_;
    }

    // 子程序結束時回傳真，被要求停止時回傳假 / True when the child exited, false when asked to stop.
    bool waitForChanges(Terminal& terminal) {
        const Fd exitFd(openPidFd(terminal.pid()));
        bool masterOpen = true;
        for (;;) {
            if (stopping_.load()) {
                return false;
            }
            if (terminal.reap(false)) {
                return true;
            }
            const auto masterEvents = static_cast<short>(POLLIN | (input_.pending() ? POLLOUT : 0));
            std::array<pollfd, SlotCount> fds{};
            fds[Wake] = {wakeRead_.value, POLLIN, 0};
            fds[Master] = {masterOpen ? terminal.master() : -1, masterEvents, 0};
            fds[Exit] = {exitFd.value, POLLIN, 0};
            if (waitForEvents(fds.data(), static_cast<int>(fds.size()), exitFd.value >= 0 ? -1 : kExitPollMs) < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            if (fds[Wake].revents & POLLIN) {
                handleWake(terminal);
            }
            if (fds[Master].revents & POLLOUT) {
                input_.flush(terminal.master());
            }
            if (fds[Master].revents & (POLLIN | POLLHUP | POLLERR)) {
                const qsizetype got = drain(terminal.master());
                masterOpen = got > 0 || (got == 0 && !(fds[Master].revents & (POLLHUP | POLLERR)));
            }
        }
    }

    void handleWake(Terminal& terminal) {
        std::array<char, kWakeBytes> sink{};
        while (::read(wakeRead_.value, sink.data(), sink.size()) > 0) {
        }
        if (resized_.exchange(false)) {
            const GridSize size = requestedSize();
            {
                std::lock_guard lock(screenMutex_);
                screen_->resize(size.columns, size.rows);
                scheduleFrame();
            }
            terminal.resize(size);
        }
        if (frameRequested_.exchange(false)) {
            publish();
        }
    }

    // 讀到暫時沒有資料為止；回傳讀到的位元組數，從端已關閉時回傳 -1。
    // Read until no data is waiting; returns the bytes read, or -1 once the slave side has closed.
    qsizetype drain(int master) {
        qsizetype total = 0;
        for (int i = 0; i < kReadsPerWake; ++i) {
            const ssize_t got = ::read(master, buffer_.data(), buffer_.size());
            if (got > 0) {
                feed(QByteArrayView(buffer_.data(), static_cast<qsizetype>(got)));
                total += got;
            } else if (got < 0 && errno == EINTR) {
                continue;
            } else {
                return got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? total : -1;
            }
        }
        return total;
    }

    // 子程序寫出的最後輸出可能還在核心的佇列裡：讀到 EOF，或等一下後放棄（孫程序可能還開著終端機）。
    // The child's final output may still be queued in the kernel: read until EOF, or give up after a short
    // wait (a grandchild may still hold the terminal).
    void drainAfterExit(int master) {
        const QDeadlineTimer deadline(kFinalDrainMs);
        while (!deadline.hasExpired()) {
            const qsizetype got = drain(master);
            if (got < 0) {
                return;
            }
            pollfd readable{master, POLLIN, 0};
            if (got == 0 && waitForEvents(&readable, 1, static_cast<int>(deadline.remainingTime())) == 0) {
                return;
            }
        }
    }

    void feed(QByteArrayView bytes) {
        if (stopping_.load()) {
            return;
        }
        const QString text = decoder_.decode(bytes);
        std::lock_guard lock(screenMutex_);
        screen_->feed(text);
        input_.push(screen_->takeReplies().toUtf8());
        scheduleFrame();
    }

    void wake() {
        // 管道滿了表示已經有待處理的喚醒 / A full pipe means a wake-up is already pending.
        const char byte = 0;
        const ssize_t written = ::write(wakeWrite_.value, &byte, 1);
        Q_UNUSED(written)
    }

    void scheduleFrame() {
        // 介面接收到通知才計時，介面忙碌時最多只排一個事件，避免輸出堆積。
        // Start the timer on the UI side so a busy UI never queues an unbounded stream of frames.
        if (!std::exchange(dirty_, true)) {
            QTimer::singleShot(kFrameIntervalMs, this, [this] {
                frameRequested_.store(true);
                wake();
            });
        }
    }

    void publish() {
        std::lock_guard lock(screenMutex_);
        if (!std::exchange(dirty_, false)) {
            return;
        }
        auto snapshot = std::make_shared<const VtScreen>(*screen_);
        emit frameReady(snapshot, screen_->takeDirty());
    }

    Launch launch_;
    GridSize size_;
    std::mutex sizeMutex_;
    std::atomic_bool stopping_ = false;
    /// 執行期間才有；結束後編號可能給別的程式用 / Set only while it runs, since the number may go to another program afterwards.
    std::atomic<qint64> processId_ = 0;
    std::atomic_bool resized_ = false;
    std::atomic_bool frameRequested_ = false;
    Fd wakeRead_;
    Fd wakeWrite_;
    InputQueue input_;
    std::vector<char> buffer_ = std::vector<char>(kReadBufferSize);
    QStringDecoder decoder_{QStringDecoder::Utf8};
    std::mutex screenMutex_;
    std::unique_ptr<VtScreen> screen_;
    bool dirty_ = false;
    QString error_;
    int exitCode_ = -1;
};

#endif

namespace {

// 只有整個應用程式結束時才等候背景工作。關閉分頁會立刻解除關聯。
// The application owns active sessions until they finish. Only application teardown joins them.
class Sessions final : public QObject {
public:
    void launch(PtySession* session) {
        session->setParent(this);
        active_.append(session);
        connect(session, &QThread::finished, this, [this, session] {
            active_.removeOne(session);
            session->deleteLater();
        });
        session->start();
    }

    ~Sessions() override {
        for (auto* session : std::as_const(active_)) {
            session->stop();
        }
        for (auto* session : std::as_const(active_)) {
            session->wait();
        }
    }

private:
    QList<PtySession*> active_;
};

Q_APPLICATION_STATIC(Sessions, sessions)

}  // namespace

bool PtyProcess::start(const std::optional<QStringList>& command, const QString& workingDirectory,
                       const QProcessEnvironment& environment, int columns, int rows, QString* error) {
    if ((command && (command->isEmpty() || command->first().isEmpty())) || isRunning()) {
        if (error) {
            *error = tr("Nothing to start");
        }
        return false;
    }
    const auto generation = ++generation_;
    auto* session = new PtySession({command.value_or(QStringList{}), workingDirectory, environment},
                                   gridSize(columns, rows));
    session_ = session;
    connect(session, &PtySession::frameReady, this,
            [this, generation](const std::shared_ptr<const VtScreen>& screen, DirtyRegion dirty) {
                if (generation_ == generation) {
                    emit screenChanged(screen, dirty);
                }
            }, Qt::QueuedConnection);
    connect(session, &QThread::finished, this, [this, generation] {
        if (generation_ != generation || !session_) {
            return;
        }
        const int code = session_->exitCode();
        const QString reason = session_->launchError();
        session_ = nullptr;
        if (!reason.isEmpty()) {
            QPointer<PtyProcess> guard(this);
            emit startFailed(reason);
            if (!guard || generation_ != generation) {
                return;
            }
        }
        emit finished(code);
    }, Qt::QueuedConnection);
    sessions()->launch(session);
    return true;
}

bool PtyProcess::isRunning() const {
    return !session_.isNull();
}

qint64 PtyProcess::processId() const {
    return session_ ? session_->processId() : 0;
}

bool PtyProcess::write(const QByteArray& bytes) {
    return session_ && session_->write(bytes);
}

void PtyProcess::resize(int columns, int rows) {
    if (session_) {
        session_->resize(gridSize(columns, rows));
    }
}

void PtyProcess::terminate() {
    ++generation_;
    if (session_) {
        session_->stop();
        session_ = nullptr;
    }
}

}  // namespace je

#include "PtyProcess.moc"
