#include "ui/ExplorerExtension.h"
#include "ui/ExplorerMenu.h"

#include <QDir>
#include <QFileInfo>
#include <QOperatingSystemVersion>
#include <QScopeGuard>
#include <qt_windows.h>
#include <appmodel.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>

namespace je {

namespace {

using Registration = ExplorerExtension::Registration;
using Result = ExplorerExtension::Result;

constexpr wchar_t kPackageFamily[] = L"JEditorNative.Explorer.Test_vajbbzdyecfcp";
constexpr DWORD kInstallTimeoutMs = 120'000;

Registration packageRegistration() {
    UINT32 count = 0;
    UINT32 length = 0;
    const LONG status = GetPackagesByPackageFamily(kPackageFamily, &count, nullptr, &length, nullptr);
    if (status == ERROR_INSUFFICIENT_BUFFER && count > 0) {
        return Registration::Present;
    }
    return status == ERROR_SUCCESS && count == 0 ? Registration::Missing : Registration::Error;
}

std::wstring installArguments(const QString& package) {
    // PowerShell 也把彎引號視為字串界線，路徑只以資料傳入。
    // PowerShell recognizes curly quotes as delimiters too, so pass the path as data.
    const QByteArray path = QDir::toNativeSeparators(package).toUtf8().toBase64();
    return QStringLiteral("-NoProfile -NonInteractive -Command \"Add-AppxPackage -AllowUnsigned -ErrorAction Stop "
                          "-Path ([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%1')))\"")
        .arg(QString::fromLatin1(path)).toStdWString();
}

Result installPackage(const QString& package) {
    wchar_t systemDir[MAX_PATH];
    const UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (!length || length >= MAX_PATH || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        return Result::Failed;
    }
    const auto uninitialize = qScopeGuard([] { CoUninitialize(); });
    const std::wstring program = std::wstring(systemDir) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    const std::wstring arguments = installArguments(package);
    SHELLEXECUTEINFOW request{};
    request.cbSize = sizeof(request);
    request.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    request.lpVerb = L"runas";
    request.lpFile = program.c_str();
    request.lpDirectory = systemDir;
    request.lpParameters = arguments.c_str();
    request.nShow = SW_HIDE;
    if (!ShellExecuteExW(&request)) {
        return GetLastError() == ERROR_CANCELLED ? Result::Cancelled : Result::Failed;
    }
    if (!request.hProcess) {
        return Result::Failed;
    }
    const auto close = qScopeGuard([process = request.hProcess] { CloseHandle(process); });
    DWORD code = 0;
    if (WaitForSingleObject(request.hProcess, kInstallTimeoutMs) != WAIT_OBJECT_0
        || !GetExitCodeProcess(request.hProcess, &code) || code != 0) {
        return Result::Failed;
    }
    return Result::Installed;
}

}  // namespace

ExplorerExtension::Result ExplorerExtension::ensureInstalled(const QString& executable) {
    return ensureInstalled(executable, QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11,
                           packageRegistration, [&executable](const QString& package) {
        if (!ExplorerMenu(executable).isEnabled()) {
            return Result::Cancelled;
        }
        return installPackage(package);
    });
}

ExplorerExtension::Result ExplorerExtension::ensureInstalled(const QString& executable, bool windows11,
                                                             const std::function<Registration()>& registration,
                                                             const std::function<Result(const QString&)>& install) {
    if (!windows11) {
        return Result::Unavailable;
    }
    const Registration state = registration();
    if (state != Registration::Missing) {
        return state == Registration::Present ? Result::AlreadyInstalled : Result::Failed;
    }
    const QFileInfo app(executable);
    const QString package = app.dir().filePath(QStringLiteral("Explorer/JEditorExplorer.msix"));
    if (!app.isAbsolute() || !QFileInfo(package).isFile()) {
        return Result::Unavailable;
    }
    const Result result = install(package);
    if (result == Result::Installed && registration() != Registration::Present) {
        return Result::Failed;
    }
    return result;
}

}  // namespace je
