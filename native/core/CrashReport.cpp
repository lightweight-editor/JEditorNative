#include "core/CrashReport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <strsafe.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define JEDITOR_HAS_BACKTRACE
#endif
#endif

namespace je {

namespace {

constexpr char kReportPrefix[] = "JEditorNative-";
constexpr int kMaxFrames = 64;
constexpr size_t kMessageBytes = 1024;
constexpr size_t kVersionBytes = 64;

// 處理函式在當掉的程式裡執行，不能配置記憶體，所以要用的東西事先放在固定的緩衝區
// The handlers run inside a crashed program and must not allocate, so everything they need sits in fixed buffers.
std::array<char, kVersionBytes> crashVersion{};
std::array<char, kMessageBytes> fatalMessage{};
std::atomic_flag reporting = ATOMIC_FLAG_INIT;
QtMessageHandler previousMessages = nullptr;

template <size_t Size>
void copyText(std::array<char, Size>& target, const QByteArray& text) {
    const size_t length = std::min<size_t>(static_cast<size_t>(text.size()), Size - 1);
    std::memcpy(target.data(), text.constData(), length);
    target.at(length) = '\0';
}

#ifdef Q_OS_WIN
void report(EXCEPTION_POINTERS* exception);
#endif

// qFatal 的文字之後就看不到了，先記下來。Windows 上 Qt 接著用 __fastfail 結束程式，不經過任何處理函式，所以在這裡就寫報告
// The text of a qFatal would be lost, so remember it. On Windows Qt then ends the program with __fastfail, which skips
// every handler, so the report is written right here.
void rememberFatalMessage(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (type == QtFatalMsg) {
        copyText(fatalMessage, message.toUtf8());
#ifdef Q_OS_WIN
        report(nullptr);
#endif
    }
    if (previousMessages != nullptr) {
        previousMessages(type, context, message);
    }
}

#ifdef Q_OS_WIN

constexpr size_t kPathChars = 1024;
constexpr DWORD kWriterTimeoutMs = 15000;
constexpr ULONG kStackGuaranteeBytes = 64 * 1024;
constexpr DWORD kHeapCorruption = 0xC0000374;  // STATUS_HEAP_CORRUPTION

std::array<wchar_t, kPathChars> crashFolder{};
LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;

struct CrashContext {
    EXCEPTION_POINTERS* exception = nullptr;
    DWORD thread = 0;
    std::array<void*, kMaxFrames> frames{};
    USHORT frameCount = 0;
};

template <typename... Values>
void writeLine(HANDLE file, const char* format, Values... values) {
    std::array<char, kPathChars * 2> line{};
    size_t length = 0;
    // 太長時截斷仍可寫出 / A truncated line is still worth writing.
    static_cast<void>(StringCchPrintfA(line.data(), line.size(), format, values...));
    if (SUCCEEDED(StringCchLengthA(line.data(), line.size(), &length))) {
        DWORD written = 0;
        WriteFile(file, line.data(), static_cast<DWORD>(length), &written, nullptr);
    }
}

void writeAddress(HANDLE file, const void* address) {
    HMODULE module = nullptr;
    std::array<char, MAX_PATH> name{};
    const bool known = GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                          static_cast<LPCSTR>(address), &module) != 0
                       && GetModuleFileNameA(module, name.data(), static_cast<DWORD>(name.size())) != 0;
    if (known) {
        const char* base = std::strrchr(name.data(), '\\');
        const auto offset = static_cast<const char*>(address) - reinterpret_cast<const char*>(module);
        writeLine(file, "  %s+0x%Ix\r\n", base != nullptr ? base + 1 : name.data(), static_cast<size_t>(offset));
    } else {
        writeLine(file, "  0x%p\r\n", address);
    }
}

void writeDump(const wchar_t* path, const CrashContext& crash) {
    using WriteDump = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                    PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    HMODULE library = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto write = library != nullptr ? reinterpret_cast<WriteDump>(reinterpret_cast<void*>(GetProcAddress(library, "MiniDumpWriteDump"))) : nullptr;
    HANDLE file = write != nullptr ? CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr) : INVALID_HANDLE_VALUE;
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION information{crash.thread, crash.exception, FALSE};
    write(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal,
          crash.exception != nullptr ? &information : nullptr, nullptr, nullptr);
    CloseHandle(file);
}

// 從出錯的位置開始列，略過處理函式與系統分派例外的那幾層 / Start at the fault, past the handler and the system's dispatch.
USHORT firstFrame(const CrashContext& crash) {
    if (crash.exception != nullptr && crash.exception->ExceptionRecord != nullptr) {
        for (USHORT i = 0; i < crash.frameCount; ++i) {
            if (crash.frames.at(i) == crash.exception->ExceptionRecord->ExceptionAddress) {
                return i;
            }
        }
    }
    return 0;
}

void writeSummary(const wchar_t* path, const CrashContext& crash, const SYSTEMTIME& now) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    writeLine(file, "JEditor Native %s\r\n", crashVersion.data());
    writeLine(file, "Time (UTC): %04d-%02d-%02d %02d:%02d:%02d\r\n", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    if (fatalMessage.front() != '\0') {
        writeLine(file, "Message: %s\r\n", fatalMessage.data());
    }
    if (crash.exception != nullptr && crash.exception->ExceptionRecord != nullptr) {
        const EXCEPTION_RECORD& record = *crash.exception->ExceptionRecord;
        writeLine(file, "Exception: 0x%08lX at\r\n", record.ExceptionCode);
        writeAddress(file, record.ExceptionAddress);
    } else {
        writeLine(file, "Exception: abort\r\n");
    }
    writeLine(file, "Stack:\r\n");
    for (USHORT i = firstFrame(crash); i < crash.frameCount; ++i) {
        writeAddress(file, crash.frames.at(i));
    }
    CloseHandle(file);
}

DWORD WINAPI writeReport(void* parameter) {
    const auto& crash = *static_cast<const CrashContext*>(parameter);
    SYSTEMTIME now{};
    GetSystemTime(&now);
    CreateDirectoryW(crashFolder.data(), nullptr);
    std::array<wchar_t, kPathChars> path{};
    for (const wchar_t* suffix : {L"txt", L"dmp"}) {
        if (FAILED(StringCchPrintfW(path.data(), path.size(), L"%s\\JEditorNative-%04d%02d%02d-%02d%02d%02d-%lu.%s", crashFolder.data(),
                                    now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(), suffix))) {
            return 0;
        }
        if (suffix[0] == L't') {
            writeSummary(path.data(), crash, now);
        } else {
            writeDump(path.data(), crash);
        }
    }
    return 0;
}

// 另開執行緒寫：堆疊溢位時目前的堆疊已經用完 / Written from another thread, as a stack overflow leaves no stack here.
void report(EXCEPTION_POINTERS* exception) {
    if (reporting.test_and_set()) {
        return;
    }
    static CrashContext crash;
    crash.exception = exception;
    crash.thread = GetCurrentThreadId();
    crash.frameCount = RtlCaptureStackBackTrace(0, kMaxFrames, crash.frames.data(), nullptr);
    if (HANDLE writer = CreateThread(nullptr, 0, &writeReport, &crash, 0, nullptr)) {
        WaitForSingleObject(writer, kWriterTimeoutMs);
        CloseHandle(writer);
    }
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* exception) {
    report(exception);
    return previousFilter != nullptr ? previousFilter(exception) : EXCEPTION_CONTINUE_SEARCH;
}

// 堆積損毀由系統直接交給 Windows 錯誤報告，不經過未處理例外的過濾器，只有向量式處理函式看得到。它不能復原，所以在這裡
// 就寫報告；其他例外照常往下傳，可能有人會處理
// Windows hands heap corruption straight to its error reporting and skips the unhandled exception filter; only a vectored
// handler sees it. It cannot be recovered from, so the report is written right here. Every other exception passes on, as
// something further down may handle it.
LONG CALLBACK onHeapCorruption(EXCEPTION_POINTERS* exception) {
    if (exception->ExceptionRecord->ExceptionCode == kHeapCorruption) {
        report(exception);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// abort() 不經過未處理例外的過濾器 / abort() bypasses the unhandled exception filter.
void onAbort(int) {
    report(nullptr);
}

void registerHandlers(const QString& folder) {
    const std::wstring native = QDir::toNativeSeparators(folder).toStdWString();
    if (FAILED(StringCchCopyW(crashFolder.data(), crashFolder.size(), native.c_str()))) {
        return;
    }
    ULONG guarantee = kStackGuaranteeBytes;
    SetThreadStackGuarantee(&guarantee);
    previousFilter = SetUnhandledExceptionFilter(&onUnhandledException);
    AddVectoredExceptionHandler(1, &onHeapCorruption);
    std::signal(SIGABRT, &onAbort);
}

#else

constexpr size_t kPathBytes = 1024;
constexpr size_t kSignalStackBytes = 64 * 1024;
constexpr mode_t kFolderMode = 0700;
constexpr mode_t kFileMode = 0600;

std::array<char, kPathBytes> crashFolder{};
alignas(16) std::array<char, kSignalStackBytes> signalStack{};

void writeText(int file, const char* text) {
    static_cast<void>(!::write(file, text, std::strlen(text)));
}

// 訊號處理函式裡不能用 snprintf，自己轉成十進位 / snprintf is not allowed in a signal handler, so convert by hand.
void writeNumber(int file, unsigned long long value) {
    std::array<char, 24> digits{};
    size_t position = digits.size() - 1;
    do {
        digits.at(--position) = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0 && position > 0);
    writeText(file, digits.data() + position);
}

void appendNumber(std::array<char, kPathBytes>& target, size_t& length, unsigned long long value) {
    std::array<char, 24> digits{};
    size_t count = 0;
    do {
        digits.at(count++) = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0 && count < digits.size());
    while (count > 0 && length + 1 < target.size()) {
        target.at(length++) = digits.at(--count);
    }
}

void appendText(std::array<char, kPathBytes>& target, size_t& length, const char* text) {
    while (*text != '\0' && length + 1 < target.size()) {
        target.at(length++) = *text++;
    }
}

// 檔名用自 1970 年起的秒數，排序和時間一致 / The name uses seconds since 1970, so sorting follows time.
int openReport() {
    ::mkdir(crashFolder.data(), kFolderMode);
    std::array<char, kPathBytes> path{};
    size_t length = 0;
    appendText(path, length, crashFolder.data());
    appendText(path, length, "/");
    appendText(path, length, kReportPrefix);
    appendNumber(path, length, static_cast<unsigned long long>(::time(nullptr)));
    appendText(path, length, "-");
    appendNumber(path, length, static_cast<unsigned long long>(::getpid()));
    appendText(path, length, ".txt");
    return ::open(path.data(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, kFileMode);
}

void onSignal(int signal) {
    if (!reporting.test_and_set()) {
        if (const int file = openReport(); file >= 0) {
            writeText(file, "JEditor Native ");
            writeText(file, crashVersion.data());
            writeText(file, "\nSignal: ");
            writeNumber(file, static_cast<unsigned long long>(signal));
            if (fatalMessage.front() != '\0') {
                writeText(file, "\nMessage: ");
                writeText(file, fatalMessage.data());
            }
            writeText(file, "\nStack:\n");
#ifdef JEDITOR_HAS_BACKTRACE
            std::array<void*, kMaxFrames> frames{};
            const int count = ::backtrace(frames.data(), kMaxFrames);
            ::backtrace_symbols_fd(frames.data(), count, file);
#endif
            ::close(file);
        }
    }
    // SA_RESETHAND 已還原預設處理：再送一次就照平常的方式結束，結束代碼與 core dump 都不變
    // SA_RESETHAND restored the default action: raising again ends the program the usual way, exit code and core included.
    ::raise(signal);
}

void registerHandlers(const QString& folder) {
    const QByteArray native = QFile::encodeName(folder);
    if (static_cast<size_t>(native.size()) >= crashFolder.size()) {
        return;
    }
    copyText(crashFolder, native);
#ifdef JEDITOR_HAS_BACKTRACE
    // 第一次呼叫會載入 libgcc 並配置記憶體，先在這裡做掉 / The first call loads libgcc and allocates, so make it now.
    std::array<void*, 1> warmUp{};
    ::backtrace(warmUp.data(), 1);
#endif
    stack_t stack{};
    stack.ss_sp = signalStack.data();
    stack.ss_size = signalStack.size();
    ::sigaltstack(&stack, nullptr);
    struct sigaction action {};
    action.sa_handler = &onSignal;
    action.sa_flags = SA_ONSTACK | static_cast<int>(SA_RESETHAND);
    // macOS 的 sigemptyset 是巨集，前面不能加 :: / On macOS sigemptyset is a macro, so it takes no :: in front.
    sigemptyset(&action.sa_mask);
    for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) {
        ::sigaction(signal, &action, nullptr);
    }
}

#endif

}  // namespace

void installCrashReporter(const QString& folder, const QByteArray& version) {
    copyText(crashVersion, version);
    registerHandlers(folder);
    previousMessages = qInstallMessageHandler(&rememberFatalMessage);
}

QStringList crashReports(const QString& folder) {
    QStringList reports;
    const auto files = QDir(folder).entryInfoList({QLatin1StringView(kReportPrefix) + QStringLiteral("*.txt")}, QDir::Files | QDir::NoSymLinks,
                                                  QDir::Name | QDir::Reversed);
    for (const QFileInfo& file : files) {
        reports.append(file.filePath());
    }
    return reports;
}

void pruneCrashReports(const QString& folder, int keep) {
    const QStringList reports = crashReports(folder);
    for (const QString& report : reports.mid(std::max(0, keep))) {
        QFile::remove(report);
        QFile::remove(report.chopped(QStringLiteral("txt").size()) + QStringLiteral("dmp"));
    }
}

}  // namespace je
