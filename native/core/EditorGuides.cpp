#include "core/EditorGuides.h"

#include <algorithm>

namespace je {

namespace {

bool isBlank(const QString& line) {
    return line.trimmed().isEmpty();
}

}  // namespace

int indentColumns(const QString& line, int tabWidth) {
    int columns = 0;
    for (const QChar ch : line) {
        if (ch == u' ') {
            ++columns;
        } else if (ch == u'\t') {
            columns += tabWidth - columns % tabWidth;
        } else {
            break;
        }
    }
    return columns;
}

QList<int> indentGuideDepths(const QStringList& lines, int indentWidth) {
    const qsizetype count = lines.size();
    QList<int> depths(count, -1);
    for (qsizetype i = 0; i < count; ++i) {
        if (!isBlank(lines[i])) {
            depths[i] = indentColumns(lines[i], indentWidth) / indentWidth;
        }
    }
    // 空白行：取上一個與下一個非空白行中較淺的深度 / Blank lines: the smaller of the neighbours' depths.
    int previous = 0;
    for (qsizetype i = 0; i < count; ++i) {
        if (depths[i] >= 0) {
            previous = depths[i];
            continue;
        }
        qsizetype next = i + 1;
        while (next < count && depths[next] < 0) {
            ++next;
        }
        const int following = next < count ? depths[next] : 0;
        const int depth = std::min(previous, following);
        for (qsizetype j = i; j < next; ++j) {
            depths[j] = depth;
        }
        i = next - 1;
    }
    return depths;
}

QList<int> indentScopeLines(const QStringList& lines, int line, int tabWidth) {
    QList<int> chain;
    if (line < 0 || line >= lines.size()) {
        return chain;
    }
    // 從這一行（空白行就往上找第一個非空白行）的縮排開始，往上找更淺的行
    // Start from this line's indentation (the first non-blank line above for a blank one) and walk up
    // to ever shallower lines.
    int current = line;
    while (current >= 0 && isBlank(lines[current])) {
        --current;
    }
    if (current < 0) {
        return chain;
    }
    int depth = indentColumns(lines[current], tabWidth);
    for (int i = current - 1; i >= 0 && depth > 0; --i) {
        if (isBlank(lines[i])) {
            continue;
        }
        const int indent = indentColumns(lines[i], tabWidth);
        if (indent < depth) {
            chain.prepend(i);
            depth = indent;
        }
    }
    return chain;
}

QList<int> parseGuideColumns(const QString& text) {
    QList<int> columns;
    for (const QString& part : text.split(u',', Qt::SkipEmptyParts)) {
        bool ok = false;
        const int column = part.trimmed().toInt(&ok);
        if (ok && column > 0 && !columns.contains(column)) {
            columns.append(column);
        }
    }
    std::sort(columns.begin(), columns.end());
    return columns;
}

}  // namespace je
