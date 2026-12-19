#include "ui/NotebookOutput.h"

#include "core/BackgroundTasks.h"
#include "core/Notebook.h"
#include "ui/PreviewDocument.h"
#include "ui/Theme.h"

#include <QBuffer>
#include <QFontMetrics>
#include <QFutureWatcher>
#include <QImageReader>
#include <QRegularExpression>
#include <QTextCursor>
#include <QTextDocument>
#include <QtConcurrentRun>

namespace je {
namespace {

constexpr int kMaxVisibleText = 32 * 1024;
constexpr int kMaxImages = 4;
constexpr int kMaxVisibleOutputs = 100;
constexpr int kMaxImageData = 4 * 1024 * 1024;
constexpr int kMaxPixels = 4 * 1024 * 1024;
constexpr int kMaxImageWidth = 960;
constexpr int kMaxImageHeight = 720;
constexpr int kOutputMargin = 12;
constexpr int kCellPaddingY = 2;
constexpr int kCellPaddingX = 8;
// 文件邊界與表格留白以 16 像素行高設計，和 UiMetrics 的 scaled() 同一個基準；這裡在背景執行緒，依傳入的字型換算。
// The document margin and table padding are designed for a 16-pixel line height, the same basis as
// UiMetrics' scaled(); this runs on a worker thread, so they are converted from the font passed in.
constexpr double kDesignLineHeight = 16.0;
// pandas 的 DataFrame 預設最多 60 列，HTML 約數十 KiB；上限留足但不讓巨大表格拖慢排版
// A pandas DataFrame shows at most 60 rows by default, a few dozen KiB of HTML. The limits leave room
// without letting a huge table slow the layout.
constexpr int kMaxHtml = 256 * 1024;
constexpr int kMaxCellHtml = 512 * 1024;

class OutputDocument final : public QTextDocument {
protected:
    // 未經信任的 Markdown 不得存取本機或網路資源。
    // A notebook may be untrusted. Never resolve file or network references in Markdown.
    QVariant loadResource(int type, const QUrl&) override {
        if (type != ImageResource) {
            return {};
        }
        QImage placeholder(1, 1, QImage::Format_ARGB32_Premultiplied);
        placeholder.fill(Qt::transparent);
        return placeholder;
    }
};

QImage decodePng(const QString& data) {
    if (data.isEmpty() || data.size() > kMaxImageData) {
        return {};
    }
    QBuffer buffer;
    buffer.setData(QByteArray::fromBase64(data.toLatin1()));
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "PNG");
    reader.setAutoDetectImageFormat(false);
    const QSize size = reader.size();
    if (!size.isValid() || static_cast<qint64>(size.width()) * size.height() > kMaxPixels) {
        return {};
    }
    reader.setScaledSize(size.boundedTo(size.scaled(kMaxImageWidth, kMaxImageHeight, Qt::KeepAspectRatio)));
    return reader.read();
}

// 輸出的 HTML 只用來排版：移除 script 與 style；連結不會開啟，圖片等資源也不會讀取（見 OutputDocument）
// Output HTML is layout only. Scripts and styles are removed, links never open and resources such as
// images are never loaded (see OutputDocument).
QString safeHtml(QString html) {
    static const QRegularExpression closed(QStringLiteral(R"j((?is)<(script|style)\b.*?</\1\s*>)j"));
    static const QRegularExpression unclosed(QStringLiteral(R"j((?is)<(script|style)\b.*$)j"));
    return html.remove(closed).remove(unclosed);
}

QString outputText(const QJsonObject& output) {
    const auto type = output.value("output_type").toString();
    if (type == "stream") {
        return notebookText(output.value("text"));
    }
    if (type == "error") {
        QStringList lines;
        for (const auto& line : output.value("traceback").toArray()) {
            lines.append(line.toString());
        }
        return lines.isEmpty() ? output.value("evalue").toString() : lines.join(u'\n');
    }
    return notebookText(output.value("data").toObject().value("text/plain"));
}

void renderResults(QTextDocument* doc, const QJsonArray& outputs, const std::atomic_bool& cancel) {
    static const QRegularExpression ansi(QStringLiteral(R"(\x1b\[[0-9;?]*[ -/]*[@-~])"));
    QTextCursor cursor(doc);
    int images = 0;
    int htmlBudget = kMaxCellHtml;
    int remaining = kMaxVisibleText;
    int displayed = 0;
    for (const auto& value : outputs) {
        if (cancel.load()) {
            return;
        }
        if (remaining <= 0 || displayed++ >= kMaxVisibleOutputs) {
            cursor.insertText(QStringLiteral("\n…"));
            break;
        }
        const QJsonObject output = value.toObject();
        const QJsonObject data = output.value("data").toObject();
        if (images < kMaxImages && data.contains("image/png")) {
            const auto png = decodePng(notebookText(data.value("image/png")));
            if (!png.isNull()) {
                ++images;
                cursor.insertImage(png);
                cursor.insertBlock();
                continue;
            }
        }
        const QString html = notebookText(data.value("text/html"));
        if (!html.isEmpty() && html.size() <= qMin(kMaxHtml, htmlBudget)) {
            htmlBudget -= static_cast<int>(html.size());
            cursor.insertHtml(safeHtml(html));
            cursor.insertBlock();
            continue;
        }
        QString text = outputText(output);
        if (text.isEmpty() && !data.isEmpty()) {
            text = QStringLiteral("[%1]").arg(data.keys().join(QStringLiteral(", ")));
        }
        const int length = static_cast<int>(qMin<qsizetype>(text.size(), remaining));
        cursor.insertText(text.left(length).remove(ansi));
        if (text.size() > remaining) {
            cursor.insertText(QStringLiteral("…"));
        }
        if (output.value("output_type").toString() != "stream") {
            cursor.insertBlock();
        }
        remaining -= length;
    }
}

RenderedDocument renderNotebookOutput(const NotebookCell& cell, const QFont& font, int width, QThread* guiThread,
                                      const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return {};
    }
    auto document = std::make_unique<OutputDocument>();
    document->setLayoutEnabled(false);
    document->setUndoRedoEnabled(false);
    // 留白依輸出字型的行高換算，換字型或縮放時跟著變 / Spacing follows the output font's line height.
    const int lineHeight = QFontMetrics(font).height();
    const auto fromDesign = [lineHeight](int designPixels) { return qRound(designPixels * lineHeight / kDesignLineHeight); };
    document->setDocumentMargin(fromDesign(kOutputMargin));
    document->setDefaultFont(font);
    // DataFrame 等表格需要留白才讀得清楚；數字靠右，與 Jupyter 相同
    // Tables such as DataFrames need padding to read well, with numbers right-aligned as in Jupyter.
    document->setDefaultStyleSheet(QStringLiteral("th, td { padding: %1px %2px; text-align: right; }")
                                       .arg(fromDesign(kCellPaddingY))
                                       .arg(fromDesign(kCellPaddingX)));
    if (cell.kind == NotebookCell::Kind::Markdown) {
        const QString suffix = cell.source.size() > kMaxVisibleText ? QStringLiteral("\n\n…") : QString();
        document->setMarkdown(cell.source.left(kMaxVisibleText) + suffix,
                              QTextDocument::MarkdownFeatures{QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    } else {
        renderResults(document.get(), cell.outputs(), cancel);
    }
    if (cancel.load()) {
        return {};
    }
    return publishPreview(std::move(document), width, guiThread, PreviewMode::Reflow);
}

}  // namespace

NotebookOutput::NotebookOutput(QWidget* parent) : QTextBrowser(parent) {
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setFrameShape(QFrame::NoFrame);
}

void NotebookOutput::resetOutput() {
    pending_.reset();
    if (cancel_) {
        cancel_->store(true);
    }
    hide();
    if (rendered_) {
        setDocument(new QTextDocument(this));
        rendered_.clear();
    }
}

void NotebookOutput::display(const NotebookCell& cell) {
    const bool markdown = cell.kind == NotebookCell::Kind::Markdown;
    if (!markdown && cell.outputs().isEmpty()) {
        resetOutput();
        return;
    }
    // 切換儲存格時只暫存最新一次要求，避免渲染佇列保留整本筆記的輸出。
    // Retain only the latest cell while rendering so a backlog cannot hold an entire notebook.
    if (cancel_) {
        cancel_->store(true);
        pending_ = std::make_shared<NotebookCell>(cell);
        return;
    }
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    cancel_ = cancel;
    auto* watcher = new QFutureWatcher<RenderedDocument>(this);
    connect(watcher, &QObject::destroyed, [cancel] { cancel->store(true); });
    BackgroundTasks::instance().watch(watcher, tr("Rendering cell output…"), [this, cancel] {
        pending_.reset();
        cancel->store(true);
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel] {
        watcher->deleteLater();
        cancel_.reset();
        if (auto next = std::move(pending_)) {
            display(*next);
        } else if (!cancel->load() && watcher->result()) {
            rendered_ = watcher->result();
            setDocument(rendered_.get());
            show();
        }
    });
    const auto face = markdown ? font() : editorFont();
    watcher->setFuture(QtConcurrent::run(previewWorkers(), [cell, face, width = viewport()->width(), gui = thread(), cancel] {
        return renderNotebookOutput(cell, face, width, gui, *cancel);
    }));
}

}  // namespace je
