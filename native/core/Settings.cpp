#include "core/Settings.h"

#include <QProcess>

namespace je {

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

QStringList pushRecent(QStringList recent, const QString& path, int limit) {
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > limit) {
        recent.removeLast();
    }
    return recent;
}

}  // namespace je
