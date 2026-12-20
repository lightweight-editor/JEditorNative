#include "core/ProcessList.h"

#include <QProcess>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#elif defined(Q_OS_LINUX)
#include <QDir>
#include <QFile>
#elif defined(Q_OS_MACOS)
#include <array>
#include <cstring>
#include <vector>

#include <libproc.h>
#include <sys/sysctl.h>
#endif

#include <algorithm>

namespace je {

namespace {

constexpr char kDefaultHost[] = "127.0.0.1";

#ifdef Q_OS_WIN
// NtQueryInformationProcess 的 ProcessCommandLineInformation（Windows 8.1 起）
// NtQueryInformationProcess's ProcessCommandLineInformation, available from Windows 8.1.
constexpr ULONG kProcessCommandLineInformation = 60;
constexpr ULONG kCommandLineBufferBytes = 64 * 1024;
using QueryInformation = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

struct UnicodeString {
    USHORT length;
    USHORT maximumLength;
    PWSTR buffer;
};

QString commandLineOf(DWORD pid, QueryInformation query) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) {
        return {};
    }
    QByteArray buffer(kCommandLineBufferBytes, Qt::Uninitialized);
    ULONG returned = 0;
    QString result;
    if (query(process, kProcessCommandLineInformation, buffer.data(), kCommandLineBufferBytes, &returned) == 0) {
        const auto* text = reinterpret_cast<const UnicodeString*>(buffer.constData());
        result = QString::fromWCharArray(text->buffer, text->length / static_cast<int>(sizeof(wchar_t)));
    }
    CloseHandle(process);
    return result;
}
#else
// 把參數接回 QProcess::splitCommand 讀得懂的一行（三個引號是字面引號）
// Join the arguments into a line QProcess::splitCommand reads back (three quotes stand for a literal one).
[[maybe_unused]] QString joinedCommandLine(const QList<QByteArray>& arguments) {
    QStringList parts;
    for (const QByteArray& argument : arguments) {
        QString text = QString::fromLocal8Bit(argument);
        if (text.isEmpty() || text.contains(u' ') || text.contains(u'\t') || text.contains(u'"')) {
            text.replace(QStringLiteral("\""), QStringLiteral("\"\"\""));
            text = u'"' + text + u'"';
        }
        parts.append(text);
    }
    return parts.join(u' ');
}
#endif

#ifdef Q_OS_LINUX
QByteArray readProcFile(const QString& pid, const char* name) {
    QFile file(QStringLiteral("/proc/%1/%2").arg(pid, QLatin1StringView(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// cmdline 以 NUL 分隔參數 / cmdline separates arguments with NUL.
QString commandLineOf(const QString& pid) {
    QByteArray raw = readProcFile(pid, "cmdline");
    if (raw.endsWith('\0')) {
        raw.chop(1);
    }
    return raw.isEmpty() ? QString() : joinedCommandLine(raw.split('\0'));
}
#elif defined(Q_OS_MACOS)
// proc_name 的名稱最多 2 * MAXCOMLEN 個字元 / proc_name returns at most 2 * MAXCOMLEN characters.
constexpr size_t kNameBytes = 64;
// 估計之後可能又多了程序，多留這麼多個位置 / Room for this many more processes started after the estimate.
constexpr size_t kExtraProcesses = 64;

std::vector<pid_t> allProcessIds() {
    const int estimate = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
    if (estimate <= 0) {
        return {};
    }
    std::vector<pid_t> pids(static_cast<size_t>(estimate) / sizeof(pid_t) + kExtraProcesses);
    const int bytes = proc_listpids(PROC_ALL_PIDS, 0, pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
    pids.resize(bytes > 0 ? static_cast<size_t>(bytes) / sizeof(pid_t) : 0);
    return pids;
}

QString processName(pid_t pid) {
    std::array<char, kNameBytes> name{};
    const int length = proc_name(pid, name.data(), static_cast<uint32_t>(name.size()));
    return length > 0 ? QString::fromLocal8Bit(name.data(), length) : QString();
}

// KERN_PROCARGS2 的內容：argc、執行檔路徑、補齊用的 NUL，再來是以 NUL 分隔的參數與環境變數。
// 只讀得到同一個使用者的程序，其他的回傳空字串。
// KERN_PROCARGS2 holds argc, the executable path, padding NULs, then the NUL-separated arguments and the
// environment. Only the same user's processes can be read; others give an empty string.
QString commandLineOf(pid_t pid) {
    int maximum = 0;
    size_t size = sizeof(maximum);
    std::array<int, 2> limit{CTL_KERN, KERN_ARGMAX};
    if (sysctl(limit.data(), static_cast<u_int>(limit.size()), &maximum, &size, nullptr, 0) != 0 || maximum <= 0) {
        return {};
    }
    QByteArray buffer(maximum, '\0');
    std::array<int, 3> query{CTL_KERN, KERN_PROCARGS2, pid};
    size = static_cast<size_t>(buffer.size());
    int argc = 0;
    if (sysctl(query.data(), static_cast<u_int>(query.size()), buffer.data(), &size, nullptr, 0) != 0
        || size < sizeof(argc)) {
        return {};
    }
    std::memcpy(&argc, buffer.constData(), sizeof(argc));
    buffer.truncate(static_cast<qsizetype>(size));
    qsizetype position = buffer.indexOf('\0', static_cast<qsizetype>(sizeof(argc)));
    while (position >= 0 && position < buffer.size() && buffer.at(position) == '\0') {
        ++position;
    }
    QList<QByteArray> arguments;
    while (position >= 0 && position < buffer.size() && arguments.size() < argc) {
        const qsizetype next = buffer.indexOf('\0', position);
        const qsizetype stop = next < 0 ? buffer.size() : next;
        arguments.append(buffer.mid(position, stop - position));
        position = stop + 1;
    }
    return arguments.isEmpty() ? QString() : joinedCommandLine(arguments);
}
#endif

}  // namespace

QList<ProcessInfo> listProcesses(const QString& namePrefix) {
    QList<ProcessInfo> result;
#ifdef Q_OS_WIN
    const auto query = reinterpret_cast<QueryInformation>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
    // 先確認函式存在再拍快照，否則快照的控制代碼會外洩。
    // Check the function before taking the snapshot so its handle is never leaked.
    if (query == nullptr) {
        return result;
    }
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return result;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        const QString name = QString::fromWCharArray(entry.szExeFile);
        if (name.startsWith(namePrefix, Qt::CaseInsensitive)) {
            result.append({static_cast<qint64>(entry.th32ProcessID), name, commandLineOf(entry.th32ProcessID, query)});
        }
    }
    CloseHandle(snapshot);
#elif defined(Q_OS_LINUX)
    // comm 是程式名稱（最多 15 個字元）/ comm is the program name, at most 15 characters.
    const QStringList entries = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : entries) {
        bool numeric = false;
        const qint64 pid = entry.toLongLong(&numeric);
        const QString name = numeric ? QString::fromLocal8Bit(readProcFile(entry, "comm")).trimmed() : QString();
        if (!name.isEmpty() && name.startsWith(namePrefix, Qt::CaseInsensitive)) {
            result.append({pid, name, commandLineOf(entry)});
        }
    }
#elif defined(Q_OS_MACOS)
    for (const pid_t pid : allProcessIds()) {
        const QString name = pid > 0 ? processName(pid) : QString();
        if (!name.isEmpty() && name.startsWith(namePrefix, Qt::CaseInsensitive)) {
            result.append({static_cast<qint64>(pid), name, commandLineOf(pid)});
        }
    }
#else
    Q_UNUSED(namePrefix)
#endif
    return result;
}

std::optional<ListenAddress> debugpyListenAddress(const QString& commandLine) {
    const QStringList arguments = QProcess::splitCommand(commandLine);
    const bool usesDebugpy = std::any_of(arguments.cbegin(), arguments.cend(),
                                         [](const QString& argument) { return argument.contains(QStringLiteral("debugpy")); });
    if (!usesDebugpy) {
        return std::nullopt;
    }
    for (qsizetype i = 0; i + 1 < arguments.size(); ++i) {
        if (arguments[i] != QStringLiteral("--listen")) {
            continue;
        }
        const QString value = arguments[i + 1];
        const qsizetype colon = value.lastIndexOf(u':');
        ListenAddress address{colon < 0 ? QLatin1StringView(kDefaultHost) : value.left(colon), value.mid(colon + 1).toInt()};
        if (address.host.isEmpty() || address.host == QStringLiteral("0.0.0.0")) {
            address.host = QLatin1StringView(kDefaultHost);
        }
        if (address.port > 0) {
            return address;
        }
    }
    return std::nullopt;
}

}  // namespace je
