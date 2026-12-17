#pragma once

#include "core/BreakpointStore.h"
#include "core/NavigationHistory.h"

#include <atomic>

namespace je {

/// 使用未儲存的文字。未開啟的檔案只在工作執行緒上限量讀取。
/// Prefer unsaved text. Only read a bounded amount from unopened files, on workers.
QString navigationText(const QString& path, const QHash<QString, QString>& buffers);
QString definitionExcerpt(QStringView text, int firstLine);

struct BookmarkGroup {
    QString path;
    QList<int> lines;
    QHash<int, QString> labels;
};

QList<BookmarkGroup> bookmarkPreviews(const BreakpointStore::Snapshot& points,
                                     const QHash<QChar, NavigationPoint>& mnemonics,
                                     const QHash<QString, QString>& buffers, const std::atomic_bool& cancel);

}  // namespace je
