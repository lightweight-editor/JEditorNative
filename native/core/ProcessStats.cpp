#include "core/ProcessStats.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <QHash>
#include <QSet>
#elif defined(Q_OS_LINUX)
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>

#include <optional>

#include <unistd.h>
#elif defined(Q_OS_MACOS)
#include <QList>
#include <QSet>

#include <vector>

#include <libproc.h>
#include <unistd.h>
#endif

namespace je {

#ifdef Q_OS_MACOS
namespace {

// 估計之後可能又多了子程序，多留這麼多個位置 / Room for this many more processes started after the estimate.
constexpr size_t kExtraProcesses = 64;

// libproc 的 proc_taskinfo：常駐記憶體，和 Linux 的 statm 同一種量法
// libproc's proc_taskinfo: the resident size, measured the same way as statm on Linux.
qint64 residentBytes(pid_t pid) {
    proc_taskinfo info{};
    const int size = proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &info, static_cast<int>(sizeof(info)));
    return size == static_cast<int>(sizeof(info)) ? static_cast<qint64>(info.pti_resident_size) : -1;
}

// 核心依目前的父程序比對，結束的父程序的子程序會改掛到 launchd，所以不必防 pid 重用
// The kernel matches the live parent, and orphans move to launchd, so a reused pid cannot mislead it.
std::vector<pid_t> childrenOf(pid_t parent) {
    const auto parentId = static_cast<uint32_t>(parent);
    const int estimate = proc_listpids(PROC_PPID_ONLY, parentId, nullptr, 0);
    if (estimate <= 0) {
        return {};
    }
    std::vector<pid_t> pids(static_cast<size_t>(estimate) / sizeof(pid_t) + kExtraProcesses);
    const int bytes = proc_listpids(PROC_PPID_ONLY, parentId, pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
    pids.resize(bytes > 0 ? static_cast<size_t>(bytes) / sizeof(pid_t) : 0);
    return pids;
}

void sampleChildren(MemorySample& result, pid_t root) {
    QList<pid_t> pending{root};
    QSet<pid_t> seen{root};
    while (!pending.isEmpty()) {
        const pid_t parent = pending.takeLast();
        for (const pid_t pid : childrenOf(parent)) {
            if (pid <= 0 || seen.contains(pid)) {
                continue;
            }
            seen.insert(pid);
            pending.append(pid);
            const qint64 bytes = residentBytes(pid);
            if (bytes < 0) {
                result.incomplete = true;
            } else {
                result.childBytes += bytes;
                ++result.children;
            }
        }
    }
}

}  // namespace
#endif

#ifdef Q_OS_LINUX
namespace {

// /proc/<pid>/stat 在名稱後的欄位：第 4 欄父程序、第 22 欄啟動時間（從 ')' 後的第 3 欄起算）
// Fields of /proc/<pid>/stat after the name: the parent is field 4 and the start time field 22, counted
// here from field 3, the first one after ')'.
constexpr qsizetype kParentField = 1;
constexpr qsizetype kStartTimeField = 19;

struct LinuxProcess {
    qint64 parent = 0;
    quint64 started = 0;
};

// statm 的第二欄是常駐頁數 / The second field of statm is the resident page count.
qint64 residentBytes(const QString& pid) {
    QFile statm(QStringLiteral("/proc/%1/statm").arg(pid));
    if (!statm.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QList<QByteArray> fields = statm.readAll().split(' ');
    if (fields.size() < 2) {
        return -1;
    }
    return fields[1].toLongLong() * static_cast<qint64>(sysconf(_SC_PAGESIZE));
}

// 名稱放在括號裡且可能含空白或括號，所以從最後一個 ')' 之後解析
// The name sits in parentheses and may itself contain spaces or parentheses, so parse after the last ')'.
std::optional<LinuxProcess> readStat(const QString& pid) {
    QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray text = file.readAll();
    const qsizetype close = text.lastIndexOf(')');
    if (close < 0) {
        return std::nullopt;
    }
    const QList<QByteArray> fields = text.mid(close + 1).simplified().split(' ');
    if (fields.size() <= kStartTimeField) {
        return std::nullopt;
    }
    return LinuxProcess{fields[kParentField].toLongLong(), fields[kStartTimeField].toULongLong()};
}

}  // namespace
#endif

qint64 currentMemoryUsage() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) {
        return static_cast<qint64>(counters.WorkingSetSize);
    }
    return -1;
#elif defined(Q_OS_LINUX)
    return residentBytes(QStringLiteral("self"));
#elif defined(Q_OS_MACOS)
    return residentBytes(getpid());
#else
    return -1;
#endif
}

qint64 budgetedMemoryUsage() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) != 0) {
        return static_cast<qint64>(counters.PrivateUsage);
    }
    return -1;
#else
    return currentMemoryUsage();
#endif
}

#ifdef Q_OS_WIN
namespace {

struct ProcessStart {
    DWORD pid;
    FILETIME started;
};

bool startedAt(HANDLE handle, FILETIME& started) {
    FILETIME ended{}, kernel{}, user{};
    return GetProcessTimes(handle, &started, &ended, &kernel, &user) != 0;
}

void sampleChildren(MemorySample& result, const QHash<DWORD, QList<DWORD>>& children, const ProcessStart& root) {
    QList<ProcessStart> pending{root};
    QSet<DWORD> seen{root.pid};
    while (!pending.isEmpty()) {
        auto parent = pending.takeLast();
        const auto ids = children.value(parent.pid);
        for (const auto pid : ids) {
            if (seen.contains(pid)) {
                continue;
            }
            seen.insert(pid);
            auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            FILETIME started{};
            PROCESS_MEMORY_COUNTERS counters{};
            if (!handle || !startedAt(handle, started)) {
                result.incomplete = true;
            } else if (CompareFileTime(&started, &parent.started) >= 0) {
                // 已回收的父處理程序 ID 可能再次分配給編輯器。略過比父程序更早啟動的子程序。
                // Reject stale parent IDs reused by a process that started after the alleged child.
                pending.append(ProcessStart{pid, started});
                if (K32GetProcessMemoryInfo(handle, &counters, sizeof(counters))) {
                    result.childBytes += static_cast<qint64>(counters.WorkingSetSize);
                    ++result.children;
                } else {
                    result.incomplete = true;
                }
            }
            if (handle) {
                CloseHandle(handle);
            }
        }
    }
}

}  // namespace
#elif defined(Q_OS_LINUX)
namespace {

void sampleChildren(MemorySample& result, const QHash<qint64, QList<qint64>>& children,
                    const QHash<qint64, quint64>& started, qint64 root) {
    QList<qint64> pending{root};
    QSet<qint64> seen{root};
    while (!pending.isEmpty()) {
        const qint64 parent = pending.takeLast();
        const auto ids = children.value(parent);
        for (const qint64 pid : ids) {
            // 已回收的 pid 可能被重用：比父程序更早啟動的不算它的子程序
            // A recycled pid may be reused: a process that started before its alleged parent is not its child.
            if (seen.contains(pid) || started.value(pid) < started.value(parent)) {
                continue;
            }
            seen.insert(pid);
            pending.append(pid);
            const qint64 bytes = residentBytes(QString::number(pid));
            if (bytes < 0) {
                result.incomplete = true;
            } else {
                result.childBytes += bytes;
                ++result.children;
            }
        }
    }
}

}  // namespace
#endif

MemorySample sampleMemory() {
    MemorySample result;
    result.editor = currentMemoryUsage();
#ifdef Q_OS_WIN
    ProcessStart root{GetCurrentProcessId(), {}};
    if (!startedAt(GetCurrentProcess(), root.started)) {
        return result;
    }
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return result;
    }
    QHash<DWORD, QList<DWORD>> children;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (auto more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        children[entry.th32ParentProcessID].append(entry.th32ProcessID);
        result.includesChildren = true;
    }
    CloseHandle(snapshot);
    sampleChildren(result, children, root);
#elif defined(Q_OS_LINUX)
    QHash<qint64, QList<qint64>> children;
    QHash<qint64, quint64> started;
    const QStringList entries = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : entries) {
        bool numeric = false;
        const qint64 pid = entry.toLongLong(&numeric);
        const std::optional<LinuxProcess> process = numeric ? readStat(entry) : std::nullopt;
        if (process) {
            children[process->parent].append(pid);
            started.insert(pid, process->started);
            result.includesChildren = true;
        }
    }
    sampleChildren(result, children, started, static_cast<qint64>(getpid()));
#elif defined(Q_OS_MACOS)
    result.includesChildren = true;
    sampleChildren(result, getpid());
#endif
    return result;
}

QString formatMegabytes(qint64 bytes) {
    constexpr double kMegabyte = 1000000.0;
    if (bytes < 0) {
        return QStringLiteral("?");
    }
    return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / kMegabyte, 0, 'f', 0);
}

}  // namespace je
