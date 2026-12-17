#include "core/TodoScan.h"

#include <QStringList>

namespace je {

const QRegularExpression& todoPattern() {
    static const QRegularExpression pattern(QStringLiteral(R"(\b(TODO|FIXME)\b)"),
                                            QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

bool isInComment(const QString& line, int column) {
    static const QStringList markers = {"#", "//", "/*", "<!--", "--", ";"};
    const QString before = line.left(column);
    for (const QString& marker : markers) {
        if (before.contains(marker)) {
            return true;
        }
    }
    // 區塊註解的續行常以 * 開頭 / Continuation lines of block comments often start with *.
    return before.trimmed().startsWith(u'*');
}

}  // namespace je
