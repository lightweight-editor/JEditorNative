#include "core/TodoScan.h"

#include <QStringList>

#include <algorithm>

namespace je {

const QRegularExpression& todoPattern() {
    static const QRegularExpression pattern(QStringLiteral(R"(\b(TODO|FIXME)\b)"),
                                            QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

qsizetype commentStart(QStringView line) {
    static const QStringList markers = {"#", "//", "/*", "<!--", "--", ";"};
    auto start = line.size();
    for (const QString& marker : markers) {
        const auto found = line.indexOf(marker);
        if (found >= 0) {
            start = std::min(start, found + marker.size());
        }
    }
    // 區塊註解的續行常以 * 開頭 / Continuation lines of block comments often start with *.
    if (line.trimmed().startsWith(u'*')) {
        start = std::min(start, line.indexOf(u'*') + 1);
    }
    return start;
}

bool isInComment(const QString& line, int column) {
    return column < line.size() && column >= commentStart(line);
}

}  // namespace je
