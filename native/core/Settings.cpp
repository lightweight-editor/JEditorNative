#include "core/Settings.h"

#include "core/LspTypes.h"

#include <QCryptographicHash>
#include <QProcess>

namespace je {

namespace {

constexpr int kProjectHashChars = 16;

}  // namespace

std::unique_ptr<QSettings> openSettings() {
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
    // 用 pathKey 雜湊，大小寫不同的同一個資料夾（Windows）得到同一組設定
    // Hash the pathKey, so the same folder spelled in another case (Windows) gets the same settings.
    const QByteArray hash = QCryptographicHash::hash(pathKey(projectRoot).toUtf8(), QCryptographicHash::Sha1).toHex();
    return QStringLiteral("projects/%1/%2").arg(QString::fromLatin1(hash.left(kProjectHashChars)), name);
}

QStringList pushRecent(QStringList recent, const QString& path, int limit) {
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > limit) {
        recent.removeLast();
    }
    return recent;
}

}  // namespace je
