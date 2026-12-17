#include "core/LanguageServers.h"

#include "core/LanguageRegistry.h"

#include <QFileInfo>
#include <QStandardPaths>

namespace je {

QString languageIdForPath(const QString& path) {
    return LanguageRegistry::instance().idForPath(path);
}

QList<QStringList> defaultServerCandidates(const QString& languageId) {
    // 伺服器清單來自語言外掛的 servers，依偏好排序（Python 先試型別推論最完整的）
    // The candidates come from the language plugin's servers, most preferred first (for Python, the
    // most complete type inference first).
    const LanguageDefinition* language = LanguageRegistry::instance().byId(languageId);
    return language != nullptr ? language->servers : QList<QStringList>();
}

QStringList resolveServerCommand(const QList<QStringList>& candidates, const ProgramFinder& finder) {
    for (const QStringList& candidate : candidates) {
        if (candidate.isEmpty()) {
            continue;
        }
        const QString program = finder(candidate.first());
        if (program.isEmpty()) {
            continue;
        }
        QStringList command = candidate;
        command[0] = program;
        return command;
    }
    return {};
}

QString findProgram(const QString& program, const QStringList& extraDirs) {
    if (QFileInfo(program).isAbsolute()) {
        return QFileInfo(program).isExecutable() ? program : QString();
    }
    if (!extraDirs.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(program, extraDirs);
        if (!found.isEmpty()) {
            return found;
        }
    }
    return QStandardPaths::findExecutable(program);
}

}  // namespace je
