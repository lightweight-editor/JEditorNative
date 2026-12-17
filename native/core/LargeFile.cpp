#include "core/LargeFile.h"

#include "core/ProjectLifecycle.h"
#include "core/TextEncodings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>

#include <algorithm>

namespace je {

namespace {

// 文件的區塊、行與字形配置都會佔記憶體，分開限制以涵蓋稠密短行及壓縮成一行的程式碼。
// Blocks and shaped glyphs also cost memory. Bound dense short lines and minified source separately.
constexpr qint64 kEditBytes = 4 * 1024 * 1024;
constexpr int kEditLines = 100000;
constexpr int kEditColumns = 32768;
// 除了原始位元組與兩份 UTF-16 文字，還要為 QTextBlock、標記與行雜湊保留空間。
// Allow for QTextBlock, markers and line hashes in addition to the bytes and two UTF-16 copies.
constexpr int kBytesPerBlock = 320;
constexpr int kTextCopies = 2;
constexpr int kPageLines = 1024;
constexpr int kPageCharacters = 16384;
constexpr qint64 kReadChunk = 64 * 1024;

bool needsPages(QStringView text) {
    int lines = 1;
    int columns = 0;
    for (const QChar ch : text) {
        if (ch == u'\n') {
            columns = 0;
            if (++lines > kEditLines) {
                return true;
            }
        } else if (++columns > kEditColumns) {
            return true;
        }
    }
    return false;
}

class PageReader {
public:
    PageReader(LargeFileImage& image, int requested) : image_(image), requested_(std::max(0, requested)) {
        image_.pageStarts.append(LspPosition{});
    }

    void append(QStringView text) {
        for (const QChar ch : text) {
            if (ch == u'\n' && afterCr_) {
                image_.separator = QStringLiteral("\r\n");
                afterCr_ = false;
                continue;
            }
            afterCr_ = ch == u'\r';
            if (afterCr_ && image_.separator == QStringLiteral("\n")) {
                image_.separator = QStringLiteral("\r");
            }
            if ((length_ >= kPageCharacters && !ch.isLowSurrogate())
                || position_.line - image_.pageStarts.constLast().line >= kPageLines) {
                image_.pageStarts.append(position_);
                length_ = 0;
                if (image_.page < requested_) {
                    image_.text.clear();
                    ++image_.page;
                }
            }
            const bool newline = afterCr_ || ch == u'\n' || ch == QChar::ParagraphSeparator;
            if (image_.page == image_.pageStarts.size() - 1) {
                image_.text.append(newline ? QChar(u'\n') : ch);
            }
            ++length_;
            if (newline) {
                ++position_.line;
                position_.character = 0;
            } else {
                ++position_.character;
            }
        }
    }

private:
    LargeFileImage& image_;
    int requested_;
    LspPosition position_;
    int length_ = 0;
    bool afterCr_ = false;
};

void streamPage(QFile& file, LargeFileImage& image, int page, const std::atomic_bool& cancel) {
    const auto codec = image.encoding == QLatin1StringView(kUtf8BomName) ? QByteArray("UTF-8") : image.encoding.toLatin1();
    QStringDecoder decoder = image.encoding == QStringLiteral("System") ? QStringDecoder(QStringDecoder::System)
                                                                        : QStringDecoder(codec.constData());
    if (!decoder.isValid()) {
        image.error = QCoreApplication::translate("CodeEditor", "Could not decode the selected encoding.");
        return;
    }
    PageReader reader(image, page);
    while (file.pos() < image.revision.size && !cancel.load(std::memory_order_relaxed)) {
        const QByteArray chunk = file.read(std::min(kReadChunk, image.revision.size - file.pos()));
        if (chunk.isEmpty()) {
            image.error = file.errorString();
            return;
        }
        const QString text = decoder.decode(chunk);
        reader.append(text);
    }
}

void readEditable(QFile& file, LargeFileImage& image, int page, const std::atomic_bool& cancel, qint64 budget) {
    const QByteArray bytes = file.read(kEditBytes + 1);
    if (cancel || bytes.size() != image.revision.size) {
        image.error = file.errorString();
        return;
    }
    if (image.encoding.isEmpty()) {
        image.encoding = detectEncoding(bytes);
    }
    auto decoded = decodeText(bytes, image.encoding);
    if (!decoded) {
        image.error = QCoreApplication::translate("CodeEditor", "Could not decode the selected encoding.");
        return;
    }
    QString& text = *decoded;
    if (text.contains(QStringLiteral("\r\n"))) {
        image.separator = QStringLiteral("\r\n");
    } else if (text.contains(u'\r')) {
        image.separator = QStringLiteral("\r");
    }
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    text.replace(QChar::ParagraphSeparator, u'\n');
    const bool oversized = needsPages(text);
    const qint64 cost = documentCost(text.size(), text.count(u'\n') + 1, bytes.size());
    if (oversized || cost > budget) {
        image.limitedByBudget = !oversized;
        PageReader(image, page).append(text);
        return;
    }
    image.editCost = cost;
    image.text = std::move(text);
    image.diskBytes = bytes;
    image.revision.digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    image.lineHashes = lineHashes(image.text);
}

}  // namespace

qint64 documentCost(qsizetype characters, qsizetype lines, qint64 bytes) {
    return std::max<qint64>(0, bytes) + characters * kTextCopies * static_cast<qint64>(sizeof(QChar))
           + lines * kBytesPerBlock;
}

ReplacementRange replacementRange(QStringView previous, QStringView next) {
    int start = 0;
    int last = static_cast<int>(previous.size());
    int end = static_cast<int>(next.size());
    while (start < last && start < end && previous[start] == next[start]) {
        ++start;
    }
    // 兩個 emoji 可能只差代理對的後半部，Qt 游標必須停在完整字元之間。
    // Emoji may share a high surrogate. Cursor edits must start and end between whole code points.
    if (start && start < last && previous[start].isLowSurrogate()) {
        --start;
    }
    while (last > start && end > start && previous[last - 1] == next[end - 1]) {
        --last;
        --end;
    }
    if (last < previous.size() && previous[last].isLowSurrogate()) {
        ++last;
        ++end;
    }
    return {start, last - start, end};
}

LargeFileImage prepareHistoryRestore(const QString& revision, const QString& current, qint64 budget) {
    LargeFileImage image;
    image.editCost = documentCost(revision.size(), revision.count(u'\n') + 1, revision.size() * 2);
    if (revision.size() > kEditBytes || image.editCost > budget || needsPages(revision)) {
        image.error = QCoreApplication::translate("CodeEditor", "This revision exceeds the editable document limit.");
        return image;
    }
    image.text = revision;
    image.change = replacementRange(current, revision);
    return image;
}

int LargeFileImage::pageFor(LspPosition position) const {
    const auto it = std::upper_bound(pageStarts.cbegin(), pageStarts.cend(), position,
                                     [](const LspPosition& a, const LspPosition& b) {
                                         return a.line == b.line ? a.character < b.character : a.line < b.line;
                                     });
    return std::max(0, static_cast<int>(it - pageStarts.cbegin()) - 1);
}

LargeFileImage readLargeFile(const QString& path, const QString& encoding, int page, const std::atomic_bool& cancel,
                             qint64 budget) {
    if (cancel) {
        return {};
    }
    LargeFileImage image;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        image.error = file.errorString();
        return image;
    }
    image.revision = {file.size(), QFileInfo(file).lastModified(), {}};
    image.encoding = encoding;
    image.separator = QStringLiteral("\n");
    if (image.revision.size <= kEditBytes) {
        readEditable(file, image, page, cancel, budget);
    } else {
        if (image.encoding.isEmpty()) {
            image.encoding = detectEncoding(file.peek(kReadChunk));
        }
        streamPage(file, image, page, cancel);
    }
    if (cancel) {
        return {};
    }
    const QFileInfo after(path);
    if (image.error.isEmpty() && (file.error() != QFile::NoError || after.lastModified() != image.revision.modified
                                  || after.size() != image.revision.size)) {
        image.error = QCoreApplication::translate("CodeEditor", "The file changed while it was being read. Reload it to try again.");
    }
    return image;
}

}  // namespace je
