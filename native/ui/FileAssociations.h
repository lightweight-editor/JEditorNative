#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

namespace je {

/// 替目前的 Windows 帳號登記「這個程式能開哪些副檔名」，讓它出現在「開啟檔案」與「預設應用程式」。
/// 只登記能力，不改目前的預設程式：Windows 只接受使用者自己選的預設。
/// Tells Windows, for the current account, which extensions this program can open, so that it is listed under "Open with" and in
/// Default apps. The current defaults stay as they are: Windows only accepts a default the user picks.
class FileAssociations {
public:
    static constexpr char kSoftware[] = "Software";
    explicit FileAssociations(QString executable, QString root = QLatin1StringView(kSoftware));

    /// 登記的是這一份程式 / The registration belongs to this copy of the program.
    bool isEnabled() const;
    /// 登記屬於別處另一份還存在的程式 / The registration belongs to a copy elsewhere that still exists.
    bool belongsToAnotherCopy() const;
    /// 已登記的副檔名，不含點，依字母排序 / The registered extensions without the dot, sorted.
    QStringList extensions() const;
    /// 取代之前的登記，包括另一份程式留下的 / Replaces an earlier registration, another copy's included.
    bool enable(const QStringList& extensions, const QString& description) const;
    /// 只移除屬於這一份程式的登記 / Removes the registration only when it belongs to this copy.
    bool disable() const;

    /// 在「預設應用程式」裡的說明 / The description in Default apps.
    static QString description();
    /// Windows 設定裡這個程式的預設應用程式頁面 / This program's page under Default apps in Windows Settings.
    static QUrl defaultAppsPage();

private:
    bool isOwner() const;
    bool write(const QStringList& extensions, const QString& description) const;
    bool removeAll() const;
    std::wstring key(const QString& path) const;

    QString executable_;
    QString root_;
};

}  // namespace je
