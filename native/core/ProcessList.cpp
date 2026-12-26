#include "core/ProcessList.h"

#include <QDir>
#include <QProcess>
#include <QTimeZone>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#elif defined(Q_OS_LINUX)
#include <QFile>
#include <unistd.h>
#elif defined(Q_OS_MACOS)
#include <array>
#include <cstring>
#include <vector>

#include <libproc.h>
#include <sys/resource.h>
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

// 先確認函式存在，不連結未公開的匯入程式庫 / Looked up at run time instead of linking an undocumented import library.
QueryInformation queryInformation() {
    static const auto query = reinterpret_cast<QueryInformation>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
    return query;
}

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

// 工作資料夾只存在程序自己的記憶體裡：PEB → 啟動參數 → CurrentDirectory。這些位置在 64 位元的 Windows 上一直沒有變過，psutil 也這樣讀
// The working folder exists only in the process's own memory: PEB, then its parameters, then CurrentDirectory. These offsets have
// never changed on 64-bit Windows, and psutil reads them as well.
constexpr ULONG kProcessBasicInformation = 0;
constexpr std::size_t kPebParameters = 0x20;
constexpr std::size_t kParametersFolder = 0x38;
constexpr USHORT kMaxFolderBytes = 32 * 1024;

struct BasicInformation {
    PVOID exitStatus;
    char* peb;
    PVOID others[4];
};

QString folderOf(HANDLE process) {
    if (process == nullptr) {
        return {};
    }
    BasicInformation basic{};
    ULONG returned = 0;
    char* parameters = nullptr;
    UnicodeString folder{};
    const auto read = [process](const char* from, void* to, SIZE_T bytes) {
        SIZE_T done = 0;
        return ReadProcessMemory(process, from, to, bytes, &done) != 0 && done == bytes;
    };
    if (queryInformation() == nullptr || queryInformation()(process, kProcessBasicInformation, &basic, sizeof(basic), &returned) != 0 || basic.peb == nullptr
        || !read(basic.peb + kPebParameters, &parameters, sizeof(parameters)) || parameters == nullptr
        || !read(parameters + kParametersFolder, &folder, sizeof(folder)) || folder.length == 0 || folder.length > kMaxFolderBytes) {
        return {};
    }
    QString path(folder.length / static_cast<int>(sizeof(wchar_t)), Qt::Uninitialized);
    return read(reinterpret_cast<const char*>(folder.buffer), path.data(), folder.length) ? QDir::cleanPath(QDir::fromNativeSeparators(path)) : QString();
}

QDateTime fromFileTime(const FILETIME& time) {
    // FILETIME 從 1601 年起算，單位是 100 奈秒 / FILETIME counts units of 100 ns from the year 1601.
    constexpr qint64 kUnitsPerMs = 10000;
    constexpr qint64 kMsTo1970 = 11644473600000;
    return QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(static_cast<quint64>(time.dwHighDateTime) << 32 | time.dwLowDateTime) / kUnitsPerMs - kMsTo1970, QTimeZone::UTC);
}

// 只要還有人握著它，結束的程序仍然打得開 / An ended process can still be opened while somebody holds it.
QDateTime startOf(HANDLE process) {
    FILETIME created{};
    FILETIME ended{};
    FILETIME kernel{};
    FILETIME user{};
    DWORD code = 0;
    const bool runs = GetExitCodeProcess(process, &code) != 0 && code == STILL_ACTIVE;
    return runs && GetProcessTimes(process, &created, &ended, &kernel, &user) != 0 ? fromFileTime(created) : QDateTime();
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

// stat 的第二欄是括號裡的名稱，可能含有空白，所以從最後一個右括號之後數起；第 4 欄是上層，第 22 欄是啟動時間
// The second field of stat is the name in parentheses, which may hold spaces, so counting starts after the last one. Field 4 is the
// parent and field 22 the start time.
constexpr qsizetype kStatParent = 1;
constexpr qsizetype kStatStarted = 19;

qint64 statField(const QString& pid, qsizetype index) {
    const QByteArray stat = readProcFile(pid, "stat");
    return stat.mid(stat.lastIndexOf(')') + 2).split(' ').value(index).toLongLong();
}

qint64 bootSeconds();

QDateTime startOf(const QString& pid) {
    const qint64 ticks = statField(pid, kStatStarted);
    return ticks > 0 && bootSeconds() > 0 ? QDateTime::fromSecsSinceEpoch(bootSeconds() + ticks / sysconf(_SC_CLK_TCK), QTimeZone::UTC) : QDateTime();
}

qint64 bootSeconds() {
    static const qint64 seconds = [] {
        QFile file(QStringLiteral("/proc/stat"));
        const QByteArray stat = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        const qsizetype at = stat.indexOf("btime ");
        return at < 0 ? 0 : stat.mid(at + 6, stat.indexOf('\n', at) - at - 6).toLongLong();
    }();
    return seconds;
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

// proc_pidinfo 不回答別的使用者（例如 sudo）的程序，sysctl 會 / proc_pidinfo does not answer for another user's process, such as one started
// with sudo, while sysctl does.
QDateTime startOf(pid_t pid) {
    std::array<int, 4> query{CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
    kinfo_proc info{};
    size_t size = sizeof(info);
    const bool runs = sysctl(query.data(), static_cast<u_int>(query.size()), &info, &size, nullptr, 0) == 0 && size == sizeof(info) && info.kp_proc.p_stat != SZOMB;
    return runs ? QDateTime::fromSecsSinceEpoch(static_cast<qint64>(info.kp_proc.p_starttime.tv_sec), QTimeZone::UTC) : QDateTime();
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

QList<ProcessInfo> allProcesses() {
    QList<ProcessInfo> result;
#ifdef Q_OS_WIN
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return result;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        result.append({static_cast<qint64>(entry.th32ProcessID), QString::fromWCharArray(entry.szExeFile), {}, static_cast<qint64>(entry.th32ParentProcessID)});
    }
    CloseHandle(snapshot);
#elif defined(Q_OS_LINUX)
    // comm 是程式名稱（最多 15 個字元）/ comm is the program name, at most 15 characters.
    const QStringList entries = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : entries) {
        bool numeric = false;
        const qint64 pid = entry.toLongLong(&numeric);
        const QString name = numeric ? QString::fromLocal8Bit(readProcFile(entry, "comm")).trimmed() : QString();
        if (!name.isEmpty()) {
            result.append({pid, name, {}, statField(entry, kStatParent)});
        }
    }
#elif defined(Q_OS_MACOS)
    for (const pid_t pid : allProcessIds()) {
        const QString name = pid > 0 ? processName(pid) : QString();
        if (!name.isEmpty()) {
            proc_bsdinfo info{};
            const bool known = proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == static_cast<int>(sizeof(info));
            result.append({static_cast<qint64>(pid), name, {}, known ? static_cast<qint64>(info.pbi_ppid) : 0});
        }
    }
#endif
    return result;
}

QString processCommandLine(qint64 pid) {
#ifdef Q_OS_WIN
    return queryInformation() != nullptr ? commandLineOf(static_cast<DWORD>(pid), queryInformation()) : QString();
#elif defined(Q_OS_LINUX)
    return commandLineOf(QString::number(pid));
#elif defined(Q_OS_MACOS)
    return commandLineOf(static_cast<pid_t>(pid));
#else
    Q_UNUSED(pid)
    return {};
#endif
}

ProcessOrigin processOrigin(qint64 pid) {
    ProcessOrigin origin;
#ifdef Q_OS_WIN
    // 以系統管理員執行的程序不讓一般權限的程式讀記憶體，所以兩種權限分開要；啟動時間仍然查得到
    // A process that runs as administrator lets no ordinary program read its memory, so the two rights are asked for separately. When it
    // started can still be told.
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (process == nullptr) {
        return origin;
    }
    origin.started = startOf(process);
    if (origin.started.isValid()) {
        HANDLE readable = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, static_cast<DWORD>(pid));
        origin.folder = folderOf(readable);
        if (readable != nullptr) {
            CloseHandle(readable);
        }
    }
    CloseHandle(process);
#elif defined(Q_OS_LINUX)
    const QString id = QString::number(pid);
    origin.started = startOf(id);
    origin.folder = QFile::symLinkTarget(QStringLiteral("/proc/%1/cwd").arg(id));
#elif defined(Q_OS_MACOS)
    origin.started = startOf(static_cast<pid_t>(pid));
    proc_vnodepathinfo paths{};
    if (proc_pidinfo(static_cast<int>(pid), PROC_PIDVNODEPATHINFO, 0, &paths, sizeof(paths)) == static_cast<int>(sizeof(paths))) {
        origin.folder = QString::fromLocal8Bit(paths.pvi_cdir.vip_path);
    }
#else
    Q_UNUSED(pid)
#endif
    return origin;
}

ProcessUse processUse(qint64 pid) {
    ProcessUse use;
#ifdef Q_OS_WIN
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)); process != nullptr) {
        PROCESS_MEMORY_COUNTERS_EX memory{};
        use.started = startOf(process);
        if (use.started.isValid() && K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)) != 0) {
            use.memory = static_cast<qint64>(memory.PrivateUsage);
        }
        CloseHandle(process);
    }
#elif defined(Q_OS_LINUX)
    const QString id = QString::number(pid);
    use.started = startOf(id);
    const QByteArray status = readProcFile(id, "status");
    constexpr char kPrivate[] = "RssAnon:";
    if (const qsizetype at = status.indexOf(kPrivate); at >= 0) {
        constexpr qint64 kBytesPerKilobyte = 1024;
        use.memory = status.mid(at + static_cast<qsizetype>(sizeof(kPrivate)) - 1).trimmed().split(' ').first().toLongLong() * kBytesPerKilobyte;
    }
#elif defined(Q_OS_MACOS)
    use.started = startOf(static_cast<pid_t>(pid));
    rusage_info_v0 usage{};
    if (proc_pid_rusage(static_cast<int>(pid), RUSAGE_INFO_V0, reinterpret_cast<rusage_info_t*>(&usage)) == 0) {
        use.memory = static_cast<qint64>(usage.ri_phys_footprint);
    }
#else
    Q_UNUSED(pid)
#endif
    return use;
}

QList<ProcessInfo> listProcesses(const QString& namePrefix) {
    QList<ProcessInfo> result = allProcesses();
    result.removeIf([&namePrefix](const ProcessInfo& process) { return !process.name.startsWith(namePrefix, Qt::CaseInsensitive); });
    for (ProcessInfo& process : result) {
        process.commandLine = processCommandLine(process.pid);
    }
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
