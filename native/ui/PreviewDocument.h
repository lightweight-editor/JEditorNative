#pragma once

#include <QFont>
#include <QSharedPointer>
#include <QString>

#include <atomic>
#include <memory>

class QTextDocument;
class QThread;
class QThreadPool;

namespace je {

struct MarkdownSnapshot {
    QString text;
    QString path;
    QFont font;
    int width;
};

using RenderedDocument = QSharedPointer<QTextDocument>;
enum class PreviewMode { Reflow, Snapshot };

/// 富文字與圖片解碼共用有限的工作槽。發佈後只允許 GUI 執行緒接觸該文件。
/// Bound rich text and image work together. Only the GUI thread can use a document after publication.
QThreadPool* previewWorkers();
RenderedDocument publishPreview(std::unique_ptr<QTextDocument> document, int width, QThread* gui, PreviewMode mode);
RenderedDocument renderMarkdown(const MarkdownSnapshot& input, QThread* gui, const std::atomic_bool& cancel);

}  // namespace je
