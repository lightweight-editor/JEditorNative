#include "core/McpFiles.h"

#include "core/LspTypes.h"
#include "core/McpProtocol.h"
#include "core/NavigationPreview.h"
#include "core/ProjectLayout.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace je {

namespace {

constexpr int kDefaultLimit = 200;
constexpr int kMaxLimit = 1000;
constexpr qsizetype kMaxFileChars = 1024 * 1024;
constexpr qsizetype kMaxLineChars = 300;

int limitOf(const QJsonObject& arguments) {
    return std::clamp(arguments.value("limit").toInt(kDefaultLimit), 1, kMaxLimit);
}

}  // namespace

// 只在工作執行緒呼叫：逐檔找含有 query 的行 / Worker only: find the lines that contain the query, file by file.
QJsonObject searchMcpFiles(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers, const QJsonObject& arguments) {
    const QString query = arguments.value("query").toString();
    if (query.isEmpty()) {
        return mcpTextResult(QStringLiteral("The query is empty."), true);
    }
    const int limit = limitOf(arguments);
    QStringList hits;
    const QDir base(root);
    for (const QString& relative : files) {
        const QString text = navigationText(base.filePath(relative), buffers);
        if (text.size() > kMaxFileChars || !text.contains(query, Qt::CaseInsensitive)) {
            continue;
        }
        const QStringList lines = text.split(u'\n');
        for (qsizetype i = 0; i < lines.size() && hits.size() < limit; ++i) {
            if (lines[i].contains(query, Qt::CaseInsensitive)) {
                hits.append(QStringLiteral("%1:%2: %3").arg(relative).arg(i + 1).arg(lines[i].trimmed().left(kMaxLineChars)));
            }
        }
        if (hits.size() >= limit) {
            break;
        }
    }
    return mcpTextResult(hits.isEmpty() ? QStringLiteral("No matches.") : hits.join(u'\n'));
}

QString mcpDiskPath(const QString& root, const QString& input) {
    if (root.isEmpty() || input.isEmpty() || input.contains(QChar::Null)) {
        return {};
    }
    const auto path = QDir::cleanPath(QDir(root).absoluteFilePath(QDir::fromNativeSeparators(input)));
    if (!isInFolder(path, root)) {
        return {};
    }
#ifdef Q_OS_WIN
    if (path.sliced(root.size()).contains(u':')) {
        return {};
    }
#endif
    const auto resolved = QFileInfo(path).canonicalFilePath();
    return !resolved.isEmpty() && isInFolder(resolved, root) ? resolved : QString();
}

QJsonObject readMcpFile(const QString& path, const QHash<QString, QString>& buffers) {
    const auto tooLarge = [] { return mcpTextResult(QStringLiteral("The file is larger than 1 MiB."), true); };
    if (const auto it = buffers.constFind(pathKey(path)); !path.isEmpty() && it != buffers.cend()) {
        return it->size() > kMaxFileChars ? tooLarge() : mcpTextResult(*it);
    }
    QFile file(path);
    if (path.isEmpty() || !QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        return mcpTextResult(QStringLiteral("The path is outside the project or is not a readable file."), true);
    }
    const QByteArray bytes = file.read(kMaxFileChars + 1);
    if (bytes.size() > kMaxFileChars) {
        return tooLarge();
    }
    if (file.error() != QFile::NoError || bytes.contains('\0') || !bytes.isValidUtf8()) {
        return mcpTextResult(QStringLiteral("The file is not readable UTF-8 text."), true);
    }
    return mcpTextResult(QString::fromUtf8(bytes));
}

QJsonObject listMcpFiles(const QStringList& files, const QJsonObject& arguments) {
    const int limit = limitOf(arguments);
    const QString filter = arguments.value("filter").toString();
    QStringList matches;
    for (const auto& file : files) {
        if (file.contains(filter, Qt::CaseInsensitive)) {
            matches.append(file);
            if (matches.size() == limit) {
                break;
            }
        }
    }
    return mcpTextResult(matches.isEmpty() ? QStringLiteral("No files match.") : matches.join(u'\n'));
}

}  // namespace je
