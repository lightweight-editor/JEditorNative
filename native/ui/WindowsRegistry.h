#pragma once

#include <QString>
#include <qt_windows.h>

#include <string>

namespace je::registry {

/// 檔案總管用來開一個檔案的命令 / The command File Explorer runs to open one file.
inline QString openCommand(const QString& executable) {
    return u'"' + executable + QStringLiteral("\" \"%1\"");
}

inline QString readText(HKEY key, const wchar_t* subkey, const wchar_t* name) {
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

inline bool writeText(HKEY key, const wchar_t* subkey, const wchar_t* name, const QString& value) {
    const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return RegSetKeyValueW(key, subkey, name, REG_SZ, value.utf16(), bytes) == ERROR_SUCCESS;
}

}  // namespace je::registry
