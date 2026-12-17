#include "core/ReplaceInFiles.h"

#include "core/TextSearch.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>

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

namespace {

// 防止大量回溯參照一次展開成數 GB / Bound the expansion of repeated backreferences.
constexpr qsizetype kMaxOutput = 2 * ProjectSearch::kMaxFileSize;

bool append(QString& out, QStringView value) {
    if (value.size() > kMaxOutput - out.size()) {
        return false;
    }
    out += value;
    return true;
}

bool expand(QString& out, QStringView replacement, const QRegularExpressionMatch& match) {
    qsizetype start = 0;
    const int groups = match.regularExpression().captureCount();
    // 保留原始比對的前後文，否則環視與行首錨點的群組會展開錯誤。
    // Use the original captures. Re-matching the substring loses lookarounds and anchors.
    for (qsizetype i = 0; i + 1 < replacement.size(); ++i) {
        if (replacement[i] != u'\\') {
            continue;
        }
        int index = replacement[i + 1].digitValue();
        if (index < 1 || index > groups) {
            continue;
        }
        if (!append(out, replacement.mid(start, i - start))) {
            return false;
        }
        ++i;
        if (i + 1 < replacement.size() && replacement[i + 1].isDigit()) {
            const int longer = index * 10 + replacement[i + 1].digitValue();
            if (longer <= groups) {
                index = longer;
                ++i;
            }
        }
        if (!append(out, match.capturedView(index))) {
            return false;
        }
        start = i + 1;
    }
    return append(out, replacement.mid(start));
}

QByteArray readVersion(const QString& path, const QByteArray& version) {
    const QFileInfo info(path);
    QFile file(path);
    if (version.isEmpty() || !info.isFile() || info.isSymLink() || info.isJunction()
        || info.size() > ProjectSearch::kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = file.read(ProjectSearch::kMaxFileSize + 1);
    if (bytes.size() > ProjectSearch::kMaxFileSize || file.error() != QFile::NoError || bytes.contains('\0')
        || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != version) {
        return {};
    }
    return bytes;
}

}  // namespace

QString replaceMatches(const QString& text, const QRegularExpression& pattern, const QString& replacement, bool regex,
                       int* count, const std::atomic_bool* cancel) {
    if (count) {
        *count = 0;
    }
    QString result;
    qsizetype last = 0;
    int replaced = 0;
    // 沿用搜尋預覽的逐行比對，原本的 CRLF、LF 可同時保留。
    // Use preview's line boundaries and leave even mixed CRLF and LF endings intact.
    for (qsizetype start = 0; start < text.size();) {
        if (cancel && cancel->load()) {
            return {};
        }
        const qsizetype newline = text.indexOf(u'\n', start);
        const qsizetype end = newline < 0 ? text.size() : newline;
        auto line = QStringView(text).mid(start, end - start);
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
        for (auto it = pattern.globalMatchView(line); it.hasNext();) {
            const auto match = it.next();
            if (cancel && cancel->load()) {
                return {};
            }
            if (match.capturedLength() == 0) {
                continue;
            }
            if (!append(result, QStringView(text).mid(last, start + match.capturedStart() - last))
                || !(regex ? expand(result, replacement, match) : append(result, replacement))) {
                return {};
            }
            last = start + match.capturedEnd();
            ++replaced;
        }
        start = end + 1;
    }
    if (!append(result, QStringView(text).mid(last))) {
        return {};
    }
    if (count) {
        *count = replaced;
    }
    return result;
}

PreparedReplacement prepareReplacement(const QString& path, const QByteArray& diskVersion, const QString& buffer,
                                       const ReplacementSpec& spec, const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return {};
    }
    QString text = buffer;
    bool bom = false;
    if (!diskVersion.isEmpty()) {
        const auto bytes = readVersion(path, diskVersion);
        if (bytes.isEmpty()) {
            return {};
        }
        bom = bytes.startsWith("\xEF\xBB\xBF");
        QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
        text = decoder.decode(bytes);
        if (decoder.hasError()) {
            return {};
        }
    }
    PreparedReplacement result;
    result.text = replaceMatches(text, spec.pattern, spec.replacement, spec.regex, &result.count, &cancel);
    if (!diskVersion.isEmpty() && result.count > 0) {
        result.bytes = result.text.toUtf8();
        result.text.clear();
        if (bom) {
            result.bytes.prepend("\xEF\xBB\xBF");
        }
    }
    return result;
}

bool commitReplacement(const QString& path, const QByteArray& diskVersion, const QByteArray& bytes,
                       const std::atomic_bool& cancel, const std::atomic_bool& opened) {
    QSaveFile save(path);
    if (cancel.load() || opened.load() || diskVersion.isEmpty() || !save.open(QIODevice::WriteOnly)
        || save.write(bytes) != bytes.size() || readVersion(path, diskVersion).isEmpty()) {
        return false;
    }
    return !cancel.load() && !opened.load() && save.commit();
}

}  // namespace je
