#include "core/PtyProcess.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
#include <QWinEventNotifier>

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

constexpr DWORD kReadBufferSize = 64 * 1024;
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

void closeHandle(void*& handle) {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
    handle = nullptr;
}

}  // namespace

bool PtyProcess::start(const QStringList& command, const QString& workingDirectory,
                       const QProcessEnvironment& environment, int columns, int rows, QString* error) {
    const auto fail = [error](const QString& reason) {
        if (error != nullptr) {
            *error = reason;
        }
        return false;
    };
    if (command.isEmpty() || running_) {
        return fail(tr("Nothing to start"));
    }
    if (!createConsole(columns, rows)) {
        releaseHandles();
        return fail(tr("Could not create a pseudo console"));
    }
    if (!spawn(command, workingDirectory, environment)) {
        const QString reason = tr("Could not start %1 (error %2)").arg(command.first()).arg(GetLastError());
        closeConsole();
        releaseHandles();
        return fail(reason);
    }
    running_ = true;
    startReader();
    exitNotifier_ = new QWinEventNotifier(process_, this);
    connect(exitNotifier_, &QWinEventNotifier::activated, this, &PtyProcess::onProcessExited);
    return true;
}

bool PtyProcess::createConsole(int columns, int rows) {
    HANDLE inputRead = nullptr;
    HANDLE outputWrite = nullptr;
    if (!CreatePipe(&inputRead, &inputWrite_, nullptr, 0)) {
        return false;
    }
    if (!CreatePipe(&outputRead_, &outputWrite, nullptr, 0)) {
        CloseHandle(inputRead);
        return false;
    }
    const COORD size{static_cast<SHORT>(std::max(1, columns)), static_cast<SHORT>(std::max(1, rows))};
    HPCON console = nullptr;
    const HRESULT created = CreatePseudoConsole(size, inputRead, outputWrite, 0, &console);
    // 虛擬終端機自己複製了這兩端，這裡的可以關掉 / The console duplicated these ends; ours can go.
    CloseHandle(inputRead);
    CloseHandle(outputWrite);
    if (FAILED(created)) {
        return false;
    }
    console_ = console;
    return true;
}

bool PtyProcess::spawn(const QStringList& command, const QString& workingDirectory,
                       const QProcessEnvironment& environment) {
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    std::vector<char> attributeBuffer(attributeSize);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(STARTUPINFOEXW);
    // 不設 STARTF_USESTDHANDLES：子程序的標準輸入輸出要是虛擬終端機本身，程式才會當它是主控台（顏色、游標）
    // No STARTF_USESTDHANDLES: the child's standard handles must be the pseudo console itself, or
    // programs treat output as redirected and drop colours and cursor control.
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
    InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeSize);
    UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console_, sizeof(HPCON),
                              nullptr, nullptr);

    const std::wstring program = QDir::toNativeSeparators(resolveProgram(command.first(), environment)).toStdWString();
    std::wstring commandLine = windowsCommandLine(command).toStdWString();
    std::wstring block = environmentBlock(environment);
    const std::wstring directory = QDir::toNativeSeparators(workingDirectory).toStdWString();
    PROCESS_INFORMATION info{};
    const BOOL ok = CreateProcessW(program.empty() ? nullptr : program.c_str(), commandLine.data(), nullptr, nullptr,
                                   FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, block.data(),
                                   directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &info);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!ok) {
        return false;
    }
    CloseHandle(info.hThread);
    process_ = info.hProcess;
    return true;
}

void PtyProcess::startReader() {
    const HANDLE output = outputRead_;
    reader_ = QThread::create([this, output] {
        std::vector<char> buffer(kReadBufferSize);
        DWORD read = 0;
        // 阻塞讀取直到虛擬終端機關閉；資料排進介面執行緒，this 消失時排隊的事件會被丟掉
        // Block until the console closes; data is queued to the UI thread, and queued calls are
        // dropped if this object is gone.
        while (ReadFile(output, buffer.data(), kReadBufferSize, &read, nullptr) && read > 0) {
            QByteArray bytes(buffer.data(), static_cast<qsizetype>(read));
            QMetaObject::invokeMethod(this, [this, bytes] { emit dataReceived(bytes); }, Qt::QueuedConnection);
        }
    });
    reader_->start();
}

void PtyProcess::onProcessExited() {
    DWORD exitCode = 0;
    GetExitCodeProcess(process_, &exitCode);
    exitNotifier_->setEnabled(false);
    running_ = false;
    // 關掉虛擬終端機，讀取執行緒才會讀到結尾；之後再通知，讓最後的輸出先送到
    // Closing the console lets the reader reach the end; finished is queued after it so the last
    // output arrives first.
    closeConsole();
    releaseHandles();
    const int code = static_cast<int>(exitCode);
    QMetaObject::invokeMethod(this, [this, code] { emit finished(code); }, Qt::QueuedConnection);
}

void PtyProcess::write(const QByteArray& bytes) {
    if (inputWrite_ == nullptr || bytes.isEmpty()) {
        return;
    }
    DWORD written = 0;
    WriteFile(inputWrite_, bytes.constData(), static_cast<DWORD>(bytes.size()), &written, nullptr);
}

void PtyProcess::resize(int columns, int rows) {
    if (console_ != nullptr) {
        ResizePseudoConsole(static_cast<HPCON>(console_),
                            COORD{static_cast<SHORT>(std::max(1, columns)), static_cast<SHORT>(std::max(1, rows))});
    }
}

void PtyProcess::terminate() {
    if (exitNotifier_ != nullptr) {
        exitNotifier_->setEnabled(false);
    }
    const bool wasRunning = running_;
    running_ = false;
    closeConsole();
    if (wasRunning && process_ != nullptr && WaitForSingleObject(process_, kStopWaitMs) == WAIT_TIMEOUT) {
        TerminateProcess(process_, kTerminatedExitCode);
    }
    releaseHandles();
}

void PtyProcess::closeConsole() {
    if (console_ != nullptr) {
        ClosePseudoConsole(static_cast<HPCON>(console_));
        console_ = nullptr;
    }
    // 虛擬終端機關閉後輸出管道會結束，讀取執行緒就會停下來
    // With the console closed the output pipe ends and the reader thread stops.
    if (reader_ != nullptr) {
        reader_->wait();
        delete reader_;
        reader_ = nullptr;
    }
}

void PtyProcess::releaseHandles() {
    closeHandle(inputWrite_);
    closeHandle(outputRead_);
    closeHandle(process_);
}

#else

bool PtyProcess::start(const QStringList&, const QString&, const QProcessEnvironment&, int, int, QString* error) {
    if (error != nullptr) {
        *error = tr("The terminal is only available on Windows for now");
    }
    return false;
}

void PtyProcess::write(const QByteArray&) {}
void PtyProcess::resize(int, int) {}
void PtyProcess::terminate() {}
void PtyProcess::onProcessExited() {}
bool PtyProcess::createConsole(int, int) {
    return false;
}
bool PtyProcess::spawn(const QStringList&, const QString&, const QProcessEnvironment&) {
    return false;
}
void PtyProcess::startReader() {}
void PtyProcess::closeConsole() {}
void PtyProcess::releaseHandles() {}

#endif

}  // namespace je
