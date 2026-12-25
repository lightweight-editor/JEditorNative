#include "core/CrowdedFolders.h"

#include <QMap>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr qint64 kMaxAnswerBytes = 1024 * 1024;

}  // namespace

QList<CrowdedFolder> crowdedFolders(const QStringList& files, int atLeast) {
    QMap<QString, int> counts;
    for (const QString& file : files) {
        for (qsizetype slash = file.indexOf(u'/'); slash >= 0; slash = file.indexOf(u'/', slash + 1)) {
            ++counts[file.first(slash)];
        }
    }
    QList<CrowdedFolder> crowded;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        // 外部根目錄不能排除 / External roots cannot be excluded.
        if (it.value() >= atLeast && !it.key().startsWith(u"..")) {
            crowded.append({it.key(), it.value()});
        }
    }
    return crowded;
}

QList<CrowdedFolder> ignoredByGit(const GitContext& git, const QList<CrowdedFolder>& folders) {
    QByteArray names;
    for (const CrowdedFolder& folder : folders) {
        names += folder.path.toUtf8() + '\0';
    }
    // 沒有一個被忽略時 git 的結束代碼是 1，不算錯誤 / Git ends with 1 when none of them is ignored, which is no error.
    const QByteArray answer = folders.isEmpty() ? QByteArray() : runGitWorker(git, {"check-ignore", "-z", "--stdin"}, names, kMaxAnswerBytes).data;
    const QStringList lines = QString::fromUtf8(answer).split(QChar::Null, Qt::SkipEmptyParts);
    const QSet<QString> ignored(lines.cbegin(), lines.cend());
    QList<CrowdedFolder> outermost;
    for (const CrowdedFolder& folder : folders) {
        const bool isBelow = std::any_of(outermost.cbegin(), outermost.cend(), [&folder](const CrowdedFolder& each) { return folder.path.startsWith(each.path + u'/'); });
        if (ignored.contains(folder.path) && !isBelow) {
            outermost.append(folder);
        }
    }
    return outermost;
}

}  // namespace je
