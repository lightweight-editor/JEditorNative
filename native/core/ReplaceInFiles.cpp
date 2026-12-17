#include "core/ReplaceInFiles.h"

#include <QRegularExpression>

#include <algorithm>
#include <iterator>

namespace je {

FileScope::FileScope(const QString& directory, const QString& mask) : prefix_(directory) {
    prefix_.replace(u'\\', u'/');
    while (prefix_.endsWith(u'/')) {
        prefix_.chop(1);
    }
    if (prefix_ == QStringLiteral(".")) {
        prefix_.clear();
    } else if (!prefix_.isEmpty()) {
        prefix_.append(u'/');
    }
    static const QRegularExpression separators(QStringLiteral("[,;]"));
    for (QString part : mask.split(separators, Qt::SkipEmptyParts)) {
        part = part.trimmed();
        if (!part.isEmpty()) {
            const bool exclude = part.startsWith(u'!');
            const auto expression = QRegularExpression::wildcardToRegularExpression(exclude ? part.mid(1) : part);
            (exclude ? excluded_ : included_).append(QRegularExpression(expression, QRegularExpression::CaseInsensitiveOption));
        }
    }
}

bool FileScope::contains(const QString& relativePath) const {
    if (!prefix_.isEmpty() && !relativePath.startsWith(prefix_, Qt::CaseInsensitive)) {
        return false;
    }
    if (included_.isEmpty() && excluded_.isEmpty()) {
        return true;
    }
    const auto name = QStringView(relativePath).mid(relativePath.lastIndexOf(u'/') + 1);
    const auto matches = [name](const QRegularExpression& mask) { return mask.matchView(name).hasMatch(); };
    return (included_.isEmpty() || std::any_of(included_.cbegin(), included_.cend(), matches))
           && std::none_of(excluded_.cbegin(), excluded_.cend(), matches);
}

bool matchesFileMask(const QString& relativePath, const QString& mask) {
    return FileScope({}, mask).contains(relativePath);
}

QStringList filterSearchFiles(const QStringList& relativeFiles, const QString& directory, const QString& mask) {
    const FileScope scope(directory, mask);
    QStringList result;
    std::copy_if(relativeFiles.cbegin(), relativeFiles.cend(), std::back_inserter(result),
                 [&scope](const QString& path) { return scope.contains(path); });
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
