#include "ui/PreviewDocument.h"

#include <QApplicationStatic>
#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QThreadPool>

#include <algorithm>

namespace je {
namespace {

constexpr qsizetype kMaxText = 256 * 1024;
constexpr qsizetype kMaxLines = 20000;
constexpr qsizetype kImageBytes = 4 * 1024 * 1024;
constexpr qint64 kDecodedPixels = 4 * 1024 * 1024;
constexpr qint64 kSourcePixels = 8 * 1024 * 1024;
constexpr int kMaxSide = 8192;
constexpr int kMaxImages = 12;
constexpr int kLargePreviewBlocks = 800;
constexpr int kLargePreviewUnits = 32 * 1024;
constexpr int kMaxWidth = 1200;
constexpr int kMaxHeight = 900;

QString localImagePath(const QUrl& url, const QString& folder) {
    if (!url.isLocalFile() || !url.host().isEmpty() || folder.isEmpty()) {
        return {};
    }
    const auto file = QDir::fromNativeSeparators(url.toLocalFile());
    if (file.startsWith("//") || !QDir::isAbsolutePath(file)) {
        return {};
    }
    const auto relative = QDir(folder).relativeFilePath(QDir::cleanPath(file));
    if (relative == ".." || relative.startsWith("../") || QDir::isAbsolutePath(relative)) {
        return {};
    }
    const QFileInfo info(file);
    if (!info.isFile() || info.size() <= 0 || info.size() > kImageBytes) {
        return {};
    }
    const auto path = info.canonicalFilePath();
    const auto resolved = QDir(folder).relativeFilePath(path);
    return path.isEmpty() || resolved.startsWith("../") || QDir::isAbsolutePath(resolved) ? QString() : path;
}

QImage readImage(const QString& fileName, qint64& remaining) {
    QFile file(fileName);
    if (fileName.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QBuffer data;
    data.setData(file.read(kImageBytes + 1));
    if (data.size() > kImageBytes || !data.open(QIODevice::ReadOnly)) {
        return {};
    }
    QImageReader reader(&data);
    const QByteArray format = reader.format().toLower();
    if (format != "png" && format != "jpeg" && format != "bmp" && format != "gif" && format != "webp") {
        return {};
    }
    const QSize source = reader.size();
    if (source.isEmpty() || source.width() > kMaxSide || source.height() > kMaxSide
        || qint64(source.width()) * source.height() > kSourcePixels) {
        return {};
    }
    const QSize target = source.boundedTo(source.scaled(kMaxWidth, kMaxHeight, Qt::KeepAspectRatio));
    const auto pixels = qint64(target.width()) * target.height();
    if (target.isEmpty() || pixels > remaining) {
        return {};
    }
    reader.setScaledSize(target);
    auto image = reader.read();
    if (image.size() != target) {
        return {};
    }
    remaining -= pixels;
    return image;
}

class MarkdownDocument final : public QTextDocument {
public:
    explicit MarkdownDocument(QThread* gui) : gui_(gui) {}

    void setFolder(const QString& path) {
        if (path.isEmpty()) {
            return;
        }
        folder_ = QFileInfo(path).dir().canonicalPath();
        if (!folder_.isEmpty()) {
            setBaseUrl(QUrl::fromLocalFile(folder_ + u'/'));
        }
    }

protected:
    QVariant loadResource(int type, const QUrl& name) override {
        if (type != ImageResource) {
            return {};
        }
        if (QThread::currentThread() != gui_ && !folder_.isEmpty() && remaining_ > 0 && requests_++ < kMaxImages) {
            const QImage image = readImage(localImagePath(baseUrl().resolved(name), folder_), remaining_);
            if (!image.isNull()) {
                // 這個覆寫不會自動填入 Qt 的快取。顯示時必須沿用工作執行緒讀到的像素。
                // Custom resource loaders must populate the cache for later paints on the GUI thread.
                addResource(type, name, image);
                return image;
            }
        }
        // 空的 QVariant 可能讓 Qt 圖片處理器直接開檔。用實際像素攔下二次讀取。
        // An empty resource can fall through to the Qt image handler. A real pixel prevents a second read.
        QImage placeholder(1, 1, QImage::Format_ARGB32_Premultiplied);
        placeholder.fill(Qt::transparent);
        addResource(type, name, placeholder);
        return placeholder;
    }

private:
    const QThread* gui_;
    QString folder_;
    qint64 remaining_ = kDecodedPixels;
    int requests_ = 0;
};

// QTextBrowser 會重設版面寬度，即使大小沒變也會重排整份文件。大型預覽只讓瀏覽器管理
// 選取與連結，繪製、座標和命中測試使用同一份已完成的排版。
// QTextBrowser resets page size even at unchanged widths. Keep interaction on the browser document,
// and use the same precomputed layout for drawing, geometry and hit testing in large previews.
class PreviewLayout final : public QAbstractTextDocumentLayout {
public:
    PreviewLayout(QTextDocument* view, QTextDocument* laidOut)
        : QAbstractTextDocumentLayout(view), source_(laidOut), layout_(laidOut->documentLayout()) {
        source_->setParent(this);
    }

    void draw(QPainter* painter, const PaintContext& context) override {
        if (context.selections.isEmpty()) {
            layout_->draw(painter, context);
            return;
        }
        auto adjusted = context;
        for (auto& selection : adjusted.selections) {
            QTextCursor cursor(source_);
            cursor.setPosition(selection.cursor.anchor());
            cursor.setPosition(selection.cursor.position(), QTextCursor::KeepAnchor);
            selection.cursor = cursor;
        }
        layout_->draw(painter, adjusted);
    }
    int hitTest(const QPointF& point, Qt::HitTestAccuracy accuracy) const override {
        return layout_->hitTest(point, accuracy);
    }
    int pageCount() const override { return layout_->pageCount(); }
    QSizeF documentSize() const override { return layout_->documentSize(); }
    QRectF frameBoundingRect(QTextFrame* frame) const override {
        auto* mapped = frame == document()->rootFrame() ? source_->rootFrame() : source_->frameAt(frame->firstPosition());
        return mapped ? layout_->frameBoundingRect(mapped) : QRectF();
    }
    QRectF blockBoundingRect(const QTextBlock& block) const override {
        return layout_->blockBoundingRect(source_->findBlock(block.position()));
    }

protected:
    void documentChanged(int, int, int) override {}

private:
    QTextDocument* source_;
    QAbstractTextDocumentLayout* layout_;
};

QString previewText(const QString& text) {
    const auto limit = std::min(kMaxText, text.size());
    qsizetype lines = 0;
    qsizetype end = 0;
    for (; end < limit; ++end) {
        if (text.at(end) == u'\n' && ++lines >= kMaxLines) {
            break;
        }
    }
    if (end == text.size()) {
        return text;
    }
    if (end > 0 && text.at(end - 1).isHighSurrogate()) {
        --end;
    }
    return text.left(end) + QStringLiteral("\n\n") + QCoreApplication::translate("MarkdownPane", "Preview shortened.");
}

}  // namespace

namespace {

// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
struct Pool final : QThreadPool {
    Pool() {
        setMaxThreadCount(2);
        setThreadPriority(QThread::LowPriority);
    }
};

Q_APPLICATION_STATIC(Pool, previewWorkersInstance)

}  // namespace

QThreadPool* previewWorkers() {
    return previewWorkersInstance();
}

RenderedDocument publishPreview(std::unique_ptr<QTextDocument> document, int width, QThread* gui, PreviewMode mode) {
    // 文件尚未掛上視窗，可在這裡完成排版。之後只移交所有權。
    // Finish layout before attaching to any widget. The handoff transfers ownership only.
    document->setTextWidth(std::max(1, width));
    document->setLayoutEnabled(true);
    document->documentLayout()->documentSize();
    const bool large = document->blockCount() > kLargePreviewBlocks || document->characterCount() > kLargePreviewUnits;
    if (mode == PreviewMode::Snapshot && large) {
        auto view = std::unique_ptr<QTextDocument>(document->clone());
        view->setUndoRedoEnabled(false);
        view->setBaseUrl(document->baseUrl());
        view->setProperty("layoutWidth", width);
        view->setDocumentLayout(new PreviewLayout(view.get(), document.release()));
        document = std::move(view);
    }
    document->moveToThread(gui);
    return RenderedDocument(document.release(), &QObject::deleteLater);
}

RenderedDocument renderMarkdown(const MarkdownSnapshot& input, QThread* gui, const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return {};
    }
    auto document = std::make_unique<MarkdownDocument>(gui);
    document->setLayoutEnabled(false);
    document->setUndoRedoEnabled(false);
    document->setDefaultFont(input.font);
    document->setFolder(input.path);
    document->setMarkdown(previewText(input.text));
    if (cancel.load()) {
        return {};
    }
    return publishPreview(std::move(document), input.width, gui, PreviewMode::Snapshot);
}

}  // namespace je
