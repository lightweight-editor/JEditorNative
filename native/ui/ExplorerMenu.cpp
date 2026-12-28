#include "ui/ExplorerMenu.h"

#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <qt_windows.h>
#include <shlobj.h>

#include <string>
#include <utility>

namespace je {

namespace {

constexpr wchar_t kOwner[] = L"JEditorNativeOwner";

QString commandFor(const QString& executable) {
    return u'"' + executable + QStringLiteral("\" \"%1\"");
}

QString readText(HKEY key, const wchar_t* subkey, const wchar_t* name) {
    DWORD bytes = 0;
    if (RegGetValueW(key, subkey, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS || bytes < sizeof(wchar_t)) {
        return {};
    }
    std::wstring value(bytes / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(key, subkey, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) {
        return {};
    }
    return QString::fromWCharArray(value.data());
}

bool writeText(HKEY key, const wchar_t* subkey, const wchar_t* name, const QString& value) {
    const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return RegSetKeyValueW(key, subkey, name, REG_SZ, value.utf16(), bytes) == ERROR_SUCCESS;
}

bool install(const std::wstring& path, const QString& executable, const QString& label) {
    HKEY key = nullptr;
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &key, &disposition) != ERROR_SUCCESS) {
        return false;
    }
    const auto close = qScopeGuard([key] { RegCloseKey(key); });
    const QString previous = readText(key, nullptr, kOwner);
    const bool created = disposition == REG_CREATED_NEW_KEY;
    const bool canReplaceCommand = !previous.isEmpty() && readText(key, L"command", nullptr) == commandFor(previous);
    if (!created && !canReplaceCommand) {
        return false;
    }
    const QString previousLabel = readText(key, nullptr, nullptr);
    const QString previousIcon = readText(key, nullptr, L"Icon");
    const QString previousSelection = readText(key, nullptr, L"MultiSelectModel");
    const bool success = writeText(key, nullptr, nullptr, label)
                         && writeText(key, nullptr, L"Icon", u'"' + executable + u'"')
                         && writeText(key, nullptr, L"MultiSelectModel", QStringLiteral("Single"))
                         && writeText(key, nullptr, kOwner, executable)
                         && writeText(key, L"command", nullptr, commandFor(executable));
    if (!success && created) {
        RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
    } else if (!success) {
        writeText(key, nullptr, kOwner, previous);
        writeText(key, nullptr, L"MultiSelectModel", previousSelection);
        writeText(key, nullptr, L"Icon", previousIcon);
        writeText(key, nullptr, nullptr, previousLabel);
    }
    return success;
}

}  // namespace

ExplorerMenu::ExplorerMenu(QString executable, QString shellKey)
    : executable_(QDir::toNativeSeparators(executable)), shellKey_(std::move(shellKey)) {}

bool ExplorerMenu::isAvailable() const {
    const QFileInfo file(executable_);
    return file.isAbsolute() && file.fileName().compare(QStringLiteral("JEditorNative.exe"), Qt::CaseInsensitive) == 0
           && !executable_.contains(u'"') && !executable_.contains(QChar::Null);
}

bool ExplorerMenu::isEnabled() const {
    const auto path = (shellKey_ + QStringLiteral("\\JEditorNative")).toStdWString();
    const QString owner = readText(HKEY_CURRENT_USER, path.c_str(), kOwner);
    return !owner.isEmpty() && owner.compare(executable_, Qt::CaseInsensitive) == 0
           && readText(HKEY_CURRENT_USER, (path + L"\\command").c_str(), nullptr) == commandFor(owner);
}

bool ExplorerMenu::setEnabled(bool enabled, const QString& label) const {
    const auto path = (shellKey_ + QStringLiteral("\\JEditorNative")).toStdWString();
    if (enabled) {
        if (!isAvailable() || !install(path, executable_, label)) {
            return false;
        }
    } else {
        if (!isEnabled()) {
            return true;
        }
        if (RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()) != ERROR_SUCCESS) {
            return false;
        }
    }
    if (shellKey_ == QLatin1StringView(kFileShell)) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    return true;
}

}  // namespace je
