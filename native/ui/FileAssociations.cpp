#include "ui/FileAssociations.h"

#include "ui/WindowsRegistry.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <shlobj.h>

#include <algorithm>
#include <utility>

namespace je {

namespace {

using registry::openCommand;
using registry::readText;
using registry::writeText;

// Windows 要求 ApplicationName 和 RegisteredApplications 裡的名稱相同
// Windows requires ApplicationName to match the name under RegisteredApplications.
constexpr char kApplicationName[] = "JEditor Native";
constexpr char kProgId[] = "JEditorNative.File";
constexpr char kProgIdKey[] = "Classes\\JEditorNative.File";
constexpr char kProductKey[] = "JEditorNative";
constexpr char kCapabilitiesKey[] = "JEditorNative\\Capabilities";
constexpr char kRegisteredKey[] = "RegisteredApplications";
constexpr wchar_t kOwner[] = L"JEditorNativeOwner";
// 登錄檔的值名稱最長 16383 個字元 / The longest value name the registry allows.
constexpr DWORD kMaxValueName = 16384;

bool isGone(LSTATUS status) {
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

/// 別的程式也用同一個機碼，只刪完全空的 / Other programs share these keys, so only an entirely empty one is deleted.
void removeIfEmpty(const std::wstring& path) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return;
    }
    DWORD subkeys = 0;
    DWORD values = 0;
    const LSTATUS status = RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    if (status == ERROR_SUCCESS && subkeys == 0 && values == 0) {
        RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str());
    }
}

QString extensionKey(const QString& extension) {
    return QStringLiteral("Classes\\.") + extension;
}

QString openWithKey(const QString& extension) {
    return extensionKey(extension) + QStringLiteral("\\OpenWithProgids");
}

}  // namespace

FileAssociations::FileAssociations(QString executable, QString root)
    : executable_(QDir::toNativeSeparators(executable)), root_(std::move(root)) {}

std::wstring FileAssociations::key(const QString& path) const {
    return (root_ + u'\\' + path).toStdWString();
}

bool FileAssociations::isOwner() const {
    const QString owner = readText(HKEY_CURRENT_USER, key(QLatin1StringView(kProgIdKey)).c_str(), kOwner);
    return !owner.isEmpty() && owner.compare(executable_, Qt::CaseInsensitive) == 0;
}

bool FileAssociations::isEnabled() const {
    const auto command = key(QLatin1StringView(kProgIdKey)) + L"\\shell\\open\\command";
    const auto name = QString::fromLatin1(kApplicationName).toStdWString();
    return isOwner() && readText(HKEY_CURRENT_USER, command.c_str(), nullptr).compare(openCommand(executable_), Qt::CaseInsensitive) == 0
           && !readText(HKEY_CURRENT_USER, key(QLatin1StringView(kRegisteredKey)).c_str(), name.c_str()).isEmpty();
}

bool FileAssociations::belongsToAnotherCopy() const {
    const QString owner = readText(HKEY_CURRENT_USER, key(QLatin1StringView(kProgIdKey)).c_str(), kOwner);
    return !owner.isEmpty() && owner.compare(executable_, Qt::CaseInsensitive) != 0 && QFileInfo::exists(owner);
}

QStringList FileAssociations::extensions() const {
    HKEY list = nullptr;
    const auto path = key(QLatin1StringView(kCapabilitiesKey)) + L"\\FileAssociations";
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &list) != ERROR_SUCCESS) {
        return {};
    }
    const auto close = qScopeGuard([list] { RegCloseKey(list); });
    QStringList result;
    std::wstring name(kMaxValueName, L'\0');
    for (DWORD index = 0;; ++index) {
        DWORD length = kMaxValueName;
        if (RegEnumValueW(list, index, name.data(), &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        const QString extension = QString::fromWCharArray(name.data(), static_cast<qsizetype>(length));
        if (extension.size() > 1 && extension.startsWith(u'.')) {
            result.append(extension.sliced(1));
        }
    }
    result.sort();
    return result;
}

bool FileAssociations::write(const QStringList& extensions, const QString& description) const {
    const QString progId = QString::fromLatin1(kProgId);
    const QString name = QString::fromLatin1(kApplicationName);
    // 不加引號，和其他程式登記的 ApplicationIcon 一致 / Unquoted, like the ApplicationIcon other programs register.
    const QString icon = executable_ + QStringLiteral(",0");
    const auto file = key(QLatin1StringView(kProgIdKey));
    const auto capabilities = key(QLatin1StringView(kCapabilitiesKey));
    const auto set = [](const std::wstring& path, const wchar_t* value, const QString& text) {
        return writeText(HKEY_CURRENT_USER, path.c_str(), value, text);
    };
    bool success = set(file, kOwner, executable_)
                   && set(file + L"\\DefaultIcon", nullptr, icon)
                   && set(file + L"\\shell\\open\\command", nullptr, openCommand(executable_))
                   && set(capabilities, L"ApplicationName", name)
                   && set(capabilities, L"ApplicationDescription", description)
                   && set(capabilities, L"ApplicationIcon", icon);
    for (const QString& extension : extensions) {
        success = success && set(capabilities + L"\\FileAssociations", (u'.' + extension).toStdWString().c_str(), progId)
                  && set(key(openWithKey(extension)), progId.toStdWString().c_str(), QString());
    }
    // 最後才公開，Windows 不會讀到寫了一半的清單 / Published last, so Windows never reads half a list.
    return success && set(key(QLatin1StringView(kRegisteredKey)), name.toStdWString().c_str(), root_ + u'\\' + QLatin1StringView(kCapabilitiesKey));
}

bool FileAssociations::enable(const QStringList& extensions, const QString& description) const {
    const QStringList previous = this->extensions();
    const auto progId = QString::fromLatin1(kProgId).toStdWString();
    const auto supported = key(QLatin1StringView(kCapabilitiesKey)) + L"\\FileAssociations";
    for (const QString& extension : previous) {
        if (!extensions.contains(extension)) {
            RegDeleteKeyValueW(HKEY_CURRENT_USER, key(openWithKey(extension)).c_str(), progId.c_str());
            RegDeleteKeyValueW(HKEY_CURRENT_USER, supported.c_str(), (u'.' + extension).toStdWString().c_str());
            removeIfEmpty(key(openWithKey(extension)));
            removeIfEmpty(key(extensionKey(extension)));
        }
    }
    const bool success = write(extensions, description);
    if (!success) {
        removeAll();
    }
    if (root_ == QLatin1StringView(kSoftware)) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    return success;
}

bool FileAssociations::disable() const {
    if (!isOwner()) {
        return true;
    }
    const bool success = removeAll();
    if (root_ == QLatin1StringView(kSoftware)) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    return success;
}

bool FileAssociations::removeAll() const {
    const auto progId = QString::fromLatin1(kProgId).toStdWString();
    const auto name = QString::fromLatin1(kApplicationName).toStdWString();
    bool success = isGone(RegDeleteKeyValueW(HKEY_CURRENT_USER, key(QLatin1StringView(kRegisteredKey)).c_str(), name.c_str()));
    for (const QString& extension : extensions()) {
        success &= isGone(RegDeleteKeyValueW(HKEY_CURRENT_USER, key(openWithKey(extension)).c_str(), progId.c_str()));
        removeIfEmpty(key(openWithKey(extension)));
        removeIfEmpty(key(extensionKey(extension)));
    }
    // 副檔名清單留到最後，前面失敗時還能再試一次 / The list of extensions goes last, so a failure above can be retried.
    success = success && isGone(RegDeleteTreeW(HKEY_CURRENT_USER, key(QLatin1StringView(kCapabilitiesKey)).c_str()))
              && isGone(RegDeleteTreeW(HKEY_CURRENT_USER, key(QLatin1StringView(kProgIdKey)).c_str()));
    removeIfEmpty(key(QLatin1StringView(kProductKey)));
    return success;
}

QString FileAssociations::description() {
    return QCoreApplication::translate("je::GeneralSettingsPage", "Review, debug and take over the code that AI writes");
}

QUrl FileAssociations::defaultAppsPage() {
    // 較舊的 Windows 會忽略參數，停在預設應用程式的首頁 / Older versions ignore the parameter and show the Default apps page itself.
    return QUrl(QStringLiteral("ms-settings:defaultapps?registeredAppUser=")
                + QString::fromLatin1(QUrl::toPercentEncoding(QString::fromLatin1(kApplicationName))));
}

}  // namespace je
