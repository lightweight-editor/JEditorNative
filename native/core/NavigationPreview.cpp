#include "core/NavigationPreview.h"

#include "core/LspTypes.h"

#include <QFile>
#include <QStringDecoder>

#include <algorithm>

namespace je {

namespace {

constexpr qint64 kMaxRead = 4 * 1024 * 1024;
constexpr int kPreviewCount = 20000;
constexpr qsizetype kLinePreview = 200;
constexpr int kDefinitionLines = 26;
constexpr qsizetype kDefinitionWidth = 512;

qsizetype indentation(QStringView line) {
    qsizetype offset = 0;
    while (offset < line.size() && line.at(offset).isSpace()) {
        ++offset;
    }
    return offset;
}

QString limited(QStringView line, qsizetype length) {
    if (line.size() <= length) {
        return line.toString();
    }
    if (line.at(length).isLowSurrogate()) {
        --length;
    }
    return line.left(length).toString() + u'…';
}

QStringView nextLine(QStringView& text) {
    const auto end = text.indexOf(u'\n');
    auto line = end < 0 ? text : text.left(end);
    text = end < 0 ? QStringView() : text.sliced(end + 1);
    return line.endsWith(u'\r') ? line.chopped(1) : line;
}

void extractBookmarks(BookmarkGroup& group, QStringView text, int& remaining, const std::atomic_bool& cancel) {
    int number = 0;
    qsizetype mark = 0;
    while (!text.isNull() && mark < group.lines.size() && remaining > 0 && !cancel.load(std::memory_order_relaxed)) {
        const auto line = nextLine(text);
        if (group.lines.at(mark) == number) {
            group.labels.insert(number, limited(line.trimmed(), kLinePreview));
            --remaining;
            ++mark;
        }
        ++number;
    }
}

}  // namespace

QString navigationText(const QString& path, const QHash<QString, QString>& buffers) {
    const auto buffer = buffers.constFind(pathKey(path));
    if (buffer != buffers.cend()) {
        return *buffer;
    }
    QFile file(path);
    if (file.size() > kMaxRead || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto bytes = file.read(kMaxRead + 1);
    if (file.error() != QFile::NoError || bytes.size() > kMaxRead || bytes.contains('\0')) {
        return {};
    }
    return QStringDecoder(QStringDecoder::Utf8).decode(bytes);
}

QString definitionExcerpt(QStringView text, int firstLine) {
    if (firstLine < 0) {
        return {};
    }
    while (firstLine-- > 0) {
        const auto newline = text.indexOf(u'\n');
        if (newline < 0) {
            return {};
        }
        text = text.sliced(newline + 1);
    }
    const auto header = nextLine(text);
    QString result = limited(header, kDefinitionWidth);
    const auto indent = indentation(header);
    qsizetype last = result.size();
    for (int i = 1; i < kDefinitionLines && !text.isEmpty(); ++i) {
        const auto line = nextLine(text);
        const auto trimmed = line.sliced(indentation(line));
        if (!trimmed.isEmpty() && line.size() - trimmed.size() <= indent) {
            break;
        }
        result += u'\n';
        result += limited(line, kDefinitionWidth);
        if (!trimmed.isEmpty()) {
            last = result.size();
        }
    }
    result.truncate(last);
    return result;
}

QList<BookmarkGroup> bookmarkPreviews(const BreakpointStore::Snapshot& points,
                                     const QHash<QChar, NavigationPoint>& mnemonics,
                                     const QHash<QString, QString>& buffers, const std::atomic_bool& cancel) {
    QList<BookmarkGroup> groups;
    auto keys = points.lines.keys();
    std::sort(keys.begin(), keys.end());
    int remaining = kPreviewCount;
    for (const QString& key : std::as_const(keys)) {
        if (cancel.load()) {
            return {};
        }
        BookmarkGroup group{points.paths.value(key), points.lines.value(key), {}};
        if (remaining > 0) {
            const auto text = navigationText(group.path, buffers);
            extractBookmarks(group, text, remaining, cancel);
        }
        for (auto it = mnemonics.cbegin(); it != mnemonics.cend(); ++it) {
            if (pathKey(it->path) == key) {
                auto& label = group.labels[it->line];
                label = QStringLiteral("[%1] %2").arg(it.key(), label);
            }
        }
        groups.append(std::move(group));
    }
    return groups;
}

}  // namespace je
