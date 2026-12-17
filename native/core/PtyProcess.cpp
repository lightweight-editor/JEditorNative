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
        screen_ = std::make_unique<VtScreen>(size.X, size.Y);
        // ConPTY 兩端都可能阻塞。寫入期間仍要能讀取輸出、處理調整大小與關閉。
        // Either ConPTY pipe can block. Input must not prevent output, resize or shutdown.
        std::thread reader([this, &console] { read(console.output()); });
        std::thread writer([this, &console] { input_.pump(console.input()); });
        waitForChanges(console);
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

#else

bool PtyProcess::start(const std::optional<QStringList>&, const QString&, const QProcessEnvironment&,
                       int, int, QString* error) {
    if (error) {
        *error = tr("The terminal is only available on Windows for now");
    }
    return false;
}

bool PtyProcess::isRunning() const { return false; }
bool PtyProcess::write(const QByteArray&) { return false; }
void PtyProcess::resize(int, int) {}
void PtyProcess::terminate() {}

#endif

}  // namespace je

#ifdef Q_OS_WIN
#include "PtyProcess.moc"
#endif
