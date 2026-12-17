#include "core/ConsoleInput.h"

#include "core/TextIndent.h"

#include <QStringList>

#include <algorithm>

namespace je {

QString prepareConsoleInput(const QString& code) {
    QStringList lines;
    for (const QString& line : QString(code).replace(QStringLiteral("\r\n"), QStringLiteral("\n")).split(u'\n')) {
        if (!line.trimmed().isEmpty()) {
            lines.append(line);
        }
    }
    if (lines.isEmpty()) {
        return {};
    }
    qsizetype common = leadingWhitespace(lines.first()).size();
    for (const QString& line : lines) {
        common = std::min(common, leadingWhitespace(line).size());
    }
    QString result;
    bool previousIndented = false;
    for (const QString& line : lines) {
        const QString text = line.mid(common);
        const bool indented = text.startsWith(u' ') || text.startsWith(u'\t');
        // 從縮排回到頂層時先送空白行，結束上一個區塊；else、elif 等接續子句除外
        // Returning to the top level first sends a blank line to close the block, except for
        // continuation clauses such as else and elif.
        static const QStringList continuations = {"else", "elif", "except", "finally", "case"};
        const QString keyword = text.section(u' ', 0, 0).section(u':', 0, 0);
        if (previousIndented && !indented && !continuations.contains(keyword)) {
            result += u'\r';
        }
        result += text + u'\r';
        previousIndented = indented;
    }
    if (previousIndented) {
        result += u'\r';
    }
    return result;
}

}  // namespace je
