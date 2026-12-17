#pragma once

#include <QByteArray>
#include <QList>
#include <QSet>
#include <QString>

namespace je {

struct GitHunk {
    int oldStart;
    int oldCount;
    int start;
    int count;
    QByteArray body;
    QByteArray id;
};

/// 差異內容只留在記憶體裡；跨次啟動只存指紋及行號。
/// Keep source bytes in memory. Only fingerprints and line numbers persist across sessions.
struct GitPatch {
    QString path;
    QByteArray fingerprint;
    QByteArray header;
    QList<GitHunk> hunks;

    QByteArray selected(const QSet<int>& indexes) const;
};

inline constexpr int kMaxGitPatchBytes = 2 * 1024 * 1024;
inline constexpr int kMaxGitHunks = 2000;

/// 只接受一個既有文字檔的零上下文差異，不切割改名、模式變更或二進位檔。
/// Accept only one zero-context text diff. Never split renames, mode changes or binary files.
GitPatch parseGitPatch(const QString& path, const QByteArray& data);

}  // namespace je
