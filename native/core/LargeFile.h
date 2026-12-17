#pragma once

#include "core/LspTypes.h"

#include <QDateTime>
#include <QSet>

#include <atomic>

namespace je {

inline constexpr qint64 kBackgroundFileBytes = 128 * 1024;
inline constexpr qint64 kLargeDocumentBudget = 64 * 1024 * 1024;

struct FileRevision {
    qint64 size = -1;
    QDateTime modified;
    QByteArray digest;
};

struct ReplacementRange {
    int start = 0;
    int remove = 0;
    int end = 0;
    bool empty() const { return start == end && remove == 0; }
};

ReplacementRange replacementRange(QStringView previous, QStringView next);
qint64 documentCost(qsizetype characters, qsizetype lines, qint64 bytes);

/// 不可把頁面的文字當成整份檔案寫回。頁首座標始終以原始文件為準。
/// Page text must never be saved as the entire document. Page starts use original document coordinates.
struct LargeFileImage {
    ReplacementRange change;
    QString text;
    QByteArray diskBytes;
    QString encoding;
    QString separator;
    FileRevision revision;
    QSet<size_t> lineHashes;
    QList<LspPosition> pageStarts;
    int page = 0;
    qint64 editCost = 0;
    bool limitedByBudget = false;
    QString error;

    bool paged() const { return !pageStarts.isEmpty(); }
    int pageFor(LspPosition position) const;
};

LargeFileImage prepareHistoryRestore(const QString& revision, const QString& current, qint64 budget);

LargeFileImage readLargeFile(const QString& path, const QString& encoding, int page, const std::atomic_bool& cancel,
                             qint64 budget = kLargeDocumentBudget);

}  // namespace je
