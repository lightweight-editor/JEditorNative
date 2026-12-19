#include "core/ProcessList.h"

#include <QProcess>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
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
