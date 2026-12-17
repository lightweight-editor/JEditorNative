#include "core/BreakpointStore.h"

#include "core/LspTypes.h"

#include <algorithm>

namespace je {

namespace {

constexpr QChar kFieldSeparator = u'\t';
constexpr QChar kLineSeparator = u',';

QList<int> sortedUnique(QList<int> lines) {
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return lines;
}

}  // namespace

QList<int> shiftBreakpointLines(const QList<int>& lines, const LineEdit& edit) {
    const int delta = edit.newEndRow - edit.oldEndRow;
    QList<int> result;
    result.reserve(lines.size());
    for (const int line : lines) {
        if (line < edit.startRow) {
            result.append(line);
        } else if (line == edit.startRow) {
            // 在行首插入（例如在這行前面按 Enter）時，原本的文字被推下去，中斷點跟著走
            // Inserting at a line start (Enter before the text, say) pushes the text down; the breakpoint follows.
            const bool pushedDown = edit.pureInsertion && edit.startColumn == 0;
            result.append(pushedDown ? line + delta : line);
        } else if (line > edit.oldEndRow) {
            result.append(line + delta);
        }
        // 位在被取代範圍內的行已經不存在，它的中斷點一併移除
        // A line inside the replaced range no longer exists, and neither does its breakpoint.
    }
    return sortedUnique(result);
}

QStringList encodeBreakpoints(const QHash<QString, QList<int>>& byPath) {
    QStringList entries;
    for (auto it = byPath.cbegin(); it != byPath.cend(); ++it) {
        QStringList numbers;
        for (const int line : it.value()) {
            numbers.append(QString::number(line));
        }
        if (!numbers.isEmpty()) {
            entries.append(numbers.join(kLineSeparator) + kFieldSeparator + it.key());
        }
    }
    entries.sort();
    return entries;
}

QHash<QString, QList<int>> decodeBreakpoints(const QStringList& entries) {
    QHash<QString, QList<int>> byPath;
    for (const QString& entry : entries) {
        const qsizetype tab = entry.indexOf(kFieldSeparator);
        if (tab <= 0) {
            continue;
        }
        QList<int> lines;
        for (const QString& number : entry.left(tab).split(kLineSeparator, Qt::SkipEmptyParts)) {
            bool ok = false;
            const int line = number.toInt(&ok);
            if (ok && line >= 0) {
                lines.append(line);
            }
        }
        const QString path = entry.mid(tab + 1);
        if (!lines.isEmpty() && !path.isEmpty()) {
            byPath.insert(path, sortedUnique(lines));
        }
    }
    return byPath;
}

BreakpointStore::BreakpointStore(QObject* parent) : QObject(parent) {}

QList<int> BreakpointStore::lines(const QString& path) const {
    return lines_.value(pathKey(path));
}

bool BreakpointStore::contains(const QString& path, int line) const {
    return lines_.value(pathKey(path)).contains(line);
}

void BreakpointStore::toggle(const QString& path, int line) {
    QList<int> current = lines(path);
    if (current.contains(line)) {
        current.removeAll(line);
    } else {
        current.append(line);
    }
    setLines(path, current);
}

void BreakpointStore::setLines(const QString& path, QList<int> lines) {
    if (path.isEmpty()) {
        return;
    }
    const QString key = pathKey(path);
    lines = sortedUnique(lines);
    if (lines == lines_.value(key)) {
        return;
    }
    if (lines.isEmpty()) {
        lines_.remove(key);
        originalPaths_.remove(key);
    } else {
        lines_.insert(key, lines);
        originalPaths_.insert(key, path);
    }
    emit changed(path);
}

QStringList BreakpointStore::paths() const {
    return originalPaths_.values();
}

void BreakpointStore::clear() {
    const QStringList cleared = paths();
    lines_.clear();
    originalPaths_.clear();
    for (const QString& path : cleared) {
        emit changed(path);
    }
}

QStringList BreakpointStore::save() const {
    QHash<QString, QList<int>> byPath;
    for (auto it = lines_.cbegin(); it != lines_.cend(); ++it) {
        byPath.insert(originalPaths_.value(it.key()), it.value());
    }
    return encodeBreakpoints(byPath);
}

void BreakpointStore::load(const QStringList& entries) {
    clear();
    const QHash<QString, QList<int>> byPath = decodeBreakpoints(entries);
    for (auto it = byPath.cbegin(); it != byPath.cend(); ++it) {
        setLines(it.key(), it.value());
    }
}

}  // namespace je
