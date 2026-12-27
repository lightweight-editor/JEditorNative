#pragma once

#include <QDir>
#ifdef Q_OS_WIN
#include <QTest>
#include <qt_windows.h>
#endif

namespace {

#ifdef Q_OS_WIN
// 子程序結束前也會占用目錄。僅查詢能否刪除，實際清理由 QTemporaryDir 負責。
// Child processes can keep a directory open. Probe for delete access and leave removal to QTemporaryDir.
bool directoryReleased(const QString& path) {
    const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), DELETE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return GetLastError() != ERROR_SHARING_VIOLATION;
    CloseHandle(handle);
    return true;
}
#endif

struct RestoreWorkingDirectory {
    const QString previous = QDir::currentPath();
    ~RestoreWorkingDirectory() {
        const auto project = QDir::currentPath();
        if (project == previous) return;
        QDir::setCurrent(previous);
#ifdef Q_OS_WIN
        const auto path = QDir::toNativeSeparators(project);
        (void)QTest::qWaitFor([&path] { return directoryReleased(path); });
#endif
    }
};

}  // namespace
