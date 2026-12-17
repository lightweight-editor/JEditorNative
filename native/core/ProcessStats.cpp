#include "core/ProcessStats.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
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

QString formatMegabytes(qint64 bytes) {
    constexpr double kMegabyte = 1024.0 * 1024.0;
    if (bytes < 0) {
        return QStringLiteral("?");
    }
    return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / kMegabyte, 0, 'f', 0);
}

}  // namespace je
