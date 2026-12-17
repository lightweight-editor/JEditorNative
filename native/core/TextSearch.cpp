#include "core/TextSearch.h"

#include <QDir>
#include <QFile>
#include <QStringDecoder>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

namespace {

// 含 NUL 位元組的檔案視為二進位檔，不搜尋
// A file with a NUL byte is treated as binary and not searched.
bool looksBinary(const QByteArray& bytes) {
    constexpr qsizetype kProbe = 8000;
    return bytes.left(kProbe).contains('\0');
}

QList<SearchHit> searchFiles(const QString& root, const QStringList& paths, const QRegularExpression& pattern,
                             const std::atomic_bool* cancel) {
    QList<SearchHit> hits;
    const QDir rootDir(root);
    for (const QString& relative : paths) {
        if (cancel->load() || hits.size() >= ProjectSearch::kMaxHits) {
            break;
        }
        QFile file(rootDir.filePath(relative));
        if (file.size() > ProjectSearch::kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray bytes = file.readAll();
        if (looksBinary(bytes)) {
            continue;
        }
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString content = decoder.decode(bytes);
        const int room = ProjectSearch::kMaxHits - static_cast<int>(hits.size());
        for (SearchHit hit : searchInText(content, pattern, room)) {
            hit.path = relative;
            hits.append(hit);
        }
    }
    return hits;
}

}  // namespace

std::optional<QRegularExpression> buildSearchPattern(const SearchOptions& options, QString* error) {
    if (options.text.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("empty search text");
        }
        return std::nullopt;
    }
    QString source = options.regex ? options.text : QRegularExpression::escape(options.text);
    if (options.wholeWord) {
        source = QStringLiteral("\\b(?:%1)\\b").arg(source);
    }
    QRegularExpression::PatternOptions flags = QRegularExpression::UseUnicodePropertiesOption;
    if (!options.caseSensitive) {
        flags |= QRegularExpression::CaseInsensitiveOption;
    }
    QRegularExpression pattern(source, flags);
    if (!pattern.isValid()) {
        if (error != nullptr) {
            *error = pattern.errorString();
        }
        return std::nullopt;
    }
    return pattern;
}

QList<SearchHit> searchInText(const QString& content, const QRegularExpression& pattern, int maxHits) {
    QList<SearchHit> hits;
    int lineNumber = 0;
    qsizetype lineStart = 0;
    while (lineStart <= content.size() && hits.size() < maxHits) {
        qsizetype lineEnd = content.indexOf(u'\n', lineStart);
        if (lineEnd < 0) {
            lineEnd = content.size();
        }
        QStringView line = QStringView(content).mid(lineStart, lineEnd - lineStart);
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
        // 逐行比對，空字串的符合（例如 a*）不算
        // Matched line by line; empty matches (from a* and the like) do not count.
        QRegularExpressionMatchIterator it = pattern.globalMatchView(line);
        while (it.hasNext() && hits.size() < maxHits) {
            const QRegularExpressionMatch match = it.next();
            if (match.capturedLength() == 0) {
                continue;
            }
            hits.append({QString(), lineNumber, static_cast<int>(match.capturedStart()),
                         static_cast<int>(match.capturedLength()), line.toString()});
        }
        lineStart = lineEnd + 1;
        ++lineNumber;
    }
    return hits;
}

ProjectSearch::ProjectSearch(QObject* parent) : QObject(parent) {}

ProjectSearch::~ProjectSearch() {
    cancel();
}

void ProjectSearch::cancel() {
    if (cancel_) {
        cancel_->store(true);
    }
    if (watcher_ != nullptr) {
        watcher_->disconnect(this);
        watcher_->waitForFinished();
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
}

void ProjectSearch::start(const QString& root, const QStringList& relativePaths, const QRegularExpression& pattern) {
    cancel();
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<QList<SearchHit>>(this);
    connect(watcher_, &QFutureWatcher<QList<SearchHit>>::finished, this, [this] {
        const QList<SearchHit> hits = watcher_->result();
        watcher_->deleteLater();
        watcher_ = nullptr;
        emit finished(hits, hits.size() >= kMaxHits);
    });
    const std::shared_ptr<std::atomic_bool> flag = cancel_;
    watcher_->setFuture(QtConcurrent::run(
        [root, relativePaths, pattern, flag] { return searchFiles(root, relativePaths, pattern, flag.get()); }));
}

}  // namespace je
