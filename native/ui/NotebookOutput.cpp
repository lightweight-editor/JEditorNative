#include "ui/NotebookOutput.h"

#include "core/Notebook.h"
#include "ui/Theme.h"

#include <QBuffer>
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

class OutputDocument final : public QTextDocument {
protected:
    // 未經信任的 Markdown 不得存取本機或網路資源。
    // A notebook may be untrusted. Never resolve file or network references in Markdown.
    QVariant loadResource(int, const QUrl&) override { return {}; }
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

void renderResults(QTextDocument* doc, const QJsonArray& outputs) {
    static const QRegularExpression ansi(QStringLiteral(R"(\x1b\[[0-9;?]*[ -/]*[@-~])"));
    QTextCursor cursor(doc);
    int images = 0;
    int remaining = kMaxVisibleText;
    int displayed = 0;
    for (const auto& value : outputs) {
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

QSharedPointer<QTextDocument> renderNotebookOutput(const NotebookCell& cell, const QFont& font, QThread* guiThread) {
    auto document = QSharedPointer<QTextDocument>(new OutputDocument, &QObject::deleteLater);
    document->setUndoRedoEnabled(false);
    document->setDocumentMargin(kOutputMargin);
    document->setDefaultFont(font);
    if (cell.kind == NotebookCell::Kind::Markdown) {
        const QString suffix = cell.source.size() > kMaxVisibleText ? QStringLiteral("\n\n…") : QString();
        document->setMarkdown(cell.source.left(kMaxVisibleText) + suffix,
                              QTextDocument::MarkdownFeatures{QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    } else {
        renderResults(document.get(), cell.outputs());
    }
    document->moveToThread(guiThread);
    return document;
}

}  // namespace

NotebookOutput::NotebookOutput(QWidget* parent) : QTextBrowser(parent) {
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setFrameShape(QFrame::NoFrame);
}

void NotebookOutput::resetOutput() {
    ++generation_;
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
    // 使用者可能已選取下一格，舊的解碼與排版結果不能蓋過它。
    // A slow image decode or Markdown layout must not replace a newer selection.
    auto* watcher = new QFutureWatcher<QSharedPointer<QTextDocument>>(this);
    const auto ticket = ++generation_;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, ticket] {
        watcher->deleteLater();
        if (ticket == generation_) {
            rendered_ = watcher->result();
            setDocument(rendered_.get());
            show();
        }
    });
    watcher->setFuture(QtConcurrent::run(renderNotebookOutput, cell, markdown ? font() : editorFont(), thread()));
}

}  // namespace je
