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
#include <QFile>
#include <unistd.h>
#endif

namespace je {

qint64 currentMemoryUsage() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) {
        return static_cast<qint64>(counters.WorkingSetSize);
    }
    return -1;
#elif defined(Q_OS_LINUX)
    // statm 的第二欄是常駐頁數 / The second field of statm is the resident page count.
    QFile statm(QStringLiteral("/proc/self/statm"));
    if (!statm.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QList<QByteArray> fields = statm.readAll().split(' ');
    if (fields.size() < 2) {
        return -1;
    }
    return fields[1].toLongLong() * static_cast<qint64>(sysconf(_SC_PAGESIZE));
#else
    return -1;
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
