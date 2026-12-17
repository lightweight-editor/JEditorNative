#include "core/TextIndent.h"

#include <QStringList>

#include <algorithm>

namespace je {

namespace {

bool opensBlock(const QString& line) {
    const QString trimmed = line.trimmed();
    return trimmed.endsWith(u':') || trimmed.endsWith(u'(') || trimmed.endsWith(u'[') || trimmed.endsWith(u'{');
}

// 各行共同的基準縮排（字元數）/ The base indentation shared by the lines, in characters.
qsizetype baseIndent(const QStringList& lines, int indentWidth) {
    qsizetype rest = -1;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        if (!lines[i].trimmed().isEmpty()) {
            const qsizetype indent = leadingWhitespace(lines[i]).size();
            rest = rest < 0 ? indent : std::min(rest, indent);
        }
    }
    const qsizetype first = leadingWhitespace(lines.first()).size();
    if (rest < 0) {
        return first;
    }
    if (first > 0) {
        return std::min(first, rest);
    }
    return std::max<qsizetype>(0, rest - (opensBlock(lines.first()) ? indentWidth : 0));
}

}  // namespace

QString leadingWhitespace(const QString& line) {
    qsizetype index = 0;
    while (index < line.size() && (line[index] == u' ' || line[index] == u'\t')) {
        ++index;
    }
    return line.left(index);
}

QString reindentPastedText(const QString& text, const QString& targetIndent, int indentWidth) {
    QStringList lines = text.split(u'\n');
    if (lines.size() < 2) {
        return text;
    }
    const qsizetype base = baseIndent(lines, indentWidth);
    lines[0] = lines[0].mid(leadingWhitespace(lines[0]).size());
    const qsizetype last = lines.size() - 1;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        QString& line = lines[i];
        if (line.trimmed().isEmpty()) {
            // 空白行不加縮排，免得留下行尾空白；但以換行結尾時，游標後面原有的文字要回到原本的縮排
            // Blank lines get no indentation, so no trailing spaces; but when the text ends with a line
            // break, what followed the caret has to come back to its indentation.
            line = i == last ? targetIndent : QString();
            continue;
        }
        const qsizetype strip = std::min(base, leadingWhitespace(line).size());
        line = targetIndent + line.mid(strip);
    }
    return lines.join(u'\n');
}

}  // namespace je
