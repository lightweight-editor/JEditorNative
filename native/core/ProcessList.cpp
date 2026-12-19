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
#endif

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
#elif defined(Q_OS_LINUX)
QByteArray readProcFile(const QString& pid, const char* name) {
    QFile file(QStringLiteral("/proc/%1/%2").arg(pid, QLatin1StringView(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// cmdline 以 NUL 分隔參數；接回 QProcess::splitCommand 讀得懂的一行（三個引號是字面引號）
// cmdline separates arguments with NUL; join them into a line QProcess::splitCommand reads back (three
// quotes stand for a literal one).
QString commandLineOf(const QString& pid) {
    QByteArray raw = readProcFile(pid, "cmdline");
    if (raw.endsWith('\0')) {
        raw.chop(1);
    }
    QStringList parts;
    for (const QByteArray& argument : raw.split('\0')) {
        QString text = QString::fromLocal8Bit(argument);
        if (text.isEmpty() || text.contains(u' ') || text.contains(u'\t') || text.contains(u'"')) {
            text.replace(QStringLiteral("\""), QStringLiteral("\"\"\""));
            text = u'"' + text + u'"';
        }
        parts.append(text);
    }
    return raw.isEmpty() ? QString() : parts.join(u' ');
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
