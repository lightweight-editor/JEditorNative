#include "core/ReplaceInFiles.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace je {

bool matchesFileMask(const QString& relativePath, const QString& mask) {
    const QStringList parts = mask.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts);
    const QString name = QFileInfo(relativePath).fileName();
    bool anyInclude = false;
    bool included = false;
    for (QString part : parts) {
        part = part.trimmed();
        if (part.isEmpty()) {
            continue;
        }
        const bool exclude = part.startsWith(u'!');
        const QRegularExpression wildcard(QRegularExpression::wildcardToRegularExpression(exclude ? part.mid(1) : part),
                                          QRegularExpression::CaseInsensitiveOption);
        const bool hit = wildcard.match(name).hasMatch();
        if (exclude && hit) {
            return false;
        }
        if (!exclude) {
            anyInclude = true;
            included = included || hit;
        }
    }
    return !anyInclude || included;
}

QStringList filterSearchFiles(const QStringList& relativeFiles, const QString& directory, const QString& mask) {
    QString prefix = QString(directory).replace(u'\\', u'/');
    while (prefix.endsWith(u'/')) {
        prefix.chop(1);
    }
    QStringList result;
    for (const QString& file : relativeFiles) {
        const bool inDirectory = prefix.isEmpty() || prefix == QStringLiteral(".")
                                 || file.startsWith(prefix + u'/', Qt::CaseInsensitive);
        if (inDirectory && matchesFileMask(file, mask)) {
            result.append(file);
        }
    }
    return result;
}

QString replaceMatches(const QString& text, const QRegularExpression& pattern, const QString& replacement, bool regex,
                       int* count) {
    QString result;
    qsizetype last = 0;
    int replaced = 0;
    for (auto it = pattern.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        if (match.capturedLength() == 0) {
            continue;
        }
        result += QStringView(text).mid(last, match.capturedStart() - last);
        if (regex) {
            // 以這一處的比對結果展開 \1 之類的參照 / Expand \1 and friends from this match.
            QString piece = match.captured(0);
            piece.replace(pattern, replacement);
            result += piece;
        } else {
            result += replacement;
        }
        last = match.capturedEnd();
        ++replaced;
    }
    result += QStringView(text).mid(last);
    if (count != nullptr) {
        *count = replaced;
    }
    return result;
}

}  // namespace je
