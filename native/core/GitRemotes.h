#pragma once

#include <QByteArray>
#include <QStringList>

namespace je {

/// `git remote` 的輸出：每行一個遠端名稱；略過空行與會被當成選項的名稱。
/// The output of `git remote`: one remote name per line; blank lines and names that would read as an
/// option are skipped.
inline QStringList parseGitRemotes(const QByteArray& output) {
    QStringList remotes;
    for (const QByteArray& line : output.split('\n')) {
        const QString name = QString::fromUtf8(line).trimmed();
        if (!name.isEmpty() && !name.startsWith(u'-') && !remotes.contains(name)) {
            remotes.append(name);
        }
    }
    return remotes;
}

/// 推送對話框預先選的遠端：有 origin 就選它，否則第一個 / The remote preselected for a push: origin when
/// present, otherwise the first.
inline qsizetype defaultPushRemote(const QStringList& remotes) {
    const qsizetype origin = remotes.indexOf(QStringLiteral("origin"));
    return origin >= 0 ? origin : 0;
}

}  // namespace je
