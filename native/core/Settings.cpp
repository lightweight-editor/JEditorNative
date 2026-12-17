#include "core/Settings.h"

#include "core/LspTypes.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QProcess>

namespace je {

int defaultIndentSize(const QString& languageId) {
    constexpr int kNarrowIndent = 2;
    static const QStringList narrow = {QStringLiteral("json"), QStringLiteral("jsonc"), QStringLiteral("yaml")};
    return narrow.contains(languageId) ? kNarrowIndent : settings_defaults::kIndentSize;
}

int indentSize(const QString& languageId) {
    constexpr int kMaximumIndent = 16;
    const int configured = openSettings()->value(QLatin1StringView(settings_keys::kEditorIndentPrefix) + languageId).toInt();
    return configured > 0 && configured <= kMaximumIndent ? configured : defaultIndentSize(languageId);
}

QString gitExecutable() {
    const QString configured = openSettings()->value(QLatin1StringView(settings_keys::kGitExecutable)).toString().trimmed();
    return configured.isEmpty() ? QStringLiteral("git") : configured;
}

std::unique_ptr<QSettings> openSettings() {
    // JEDITOR_CONFIG_DIR 讓測試與可攜安裝把設定放在別處，不碰使用者的設定檔
    // JEDITOR_CONFIG_DIR lets tests and portable installs keep settings elsewhere, away from the user's file.
    const QString directory = qEnvironmentVariable("JEDITOR_CONFIG_DIR");
    if (!directory.isEmpty()) {
        return std::make_unique<QSettings>(directory + QStringLiteral("/JEditorNative.ini"), QSettings::IniFormat);
    }
    return std::make_unique<QSettings>(QSettings::IniFormat, QSettings::UserScope, "JEditorNative", "JEditorNative");
}

QStringList serverOverride(const QSettings& settings, const QString& languageId) {
    const QString command = settings.value(QString(settings_keys::kServerPrefix) + languageId).toString().trimmed();
    if (command.isEmpty()) {
        return {};
    }
    // 以引號規則切開，不經過殼層，所以不會有指令注入
    // Split by quoting rules without going through a shell, so nothing can be injected.
    return QProcess::splitCommand(command);
}

QString projectKey(const QString& projectRoot, const QString& name) {
    return projectGroup(projectRoot) + u'/' + name;
}

QStringList pushRecent(QStringList recent, const QString& path, int limit) {
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > limit) {
        recent.removeLast();
    }
    return recent;
}

QString projectGroup(const QString& root) {
    constexpr int kHashLength = 16;
    const QByteArray digest = QCryptographicHash::hash(pathKey(root).toUtf8(), QCryptographicHash::Sha1);
    return QStringLiteral("project-") + QString::fromLatin1(digest.toHex().left(kHashLength));
}

QString configDirectory() {
    return QFileInfo(openSettings()->fileName()).absolutePath();
}

std::optional<double> parseUiScale(const QString& text) {
    constexpr double kMinimumScale = 0.5;
    constexpr double kMaximumScale = 3.0;
    constexpr double kPercent = 100.0;
    QString value = text.trimmed();
    if (value.isEmpty() || value.compare(QStringLiteral("auto"), Qt::CaseInsensitive) == 0) {
        return std::nullopt;
    }
    const bool percent = value.endsWith(u'%');
    if (percent) {
        value.chop(1);
    }
    bool ok = false;
    double scale = value.toDouble(&ok);
    if (!ok) {
        return std::nullopt;
    }
    if (percent) {
        scale /= kPercent;
    }
    if (scale < kMinimumScale || scale > kMaximumScale) {
        return std::nullopt;
    }
    return scale;
}

QString actionSettingsName(const QString& menuText) {
    // 去掉助記符號、Tab 後面的快捷鍵說明與省略號，每個字首字母大寫後接起來
    // Drop the mnemonic marker, the shortcut hint after a tab and the ellipsis, then join the words
    // with their first letters capitalised.
    const QString text = menuText.section(u'\t', 0, 0).remove(u'&');
    QString name;
    bool startOfWord = true;
    for (const QChar ch : text) {
        if (!ch.isLetterOrNumber()) {
            startOfWord = true;
            continue;
        }
        name.append(startOfWord ? ch.toUpper() : ch);
        startOfWord = false;
    }
    return name;
}

}  // namespace je
