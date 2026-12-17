#include "core/TextSearch.h"

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"
#include "core/ReplaceInFiles.h"
#include "core/TodoScan.h"

#include <algorithm>
#include <QCryptographicHash>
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

void searchFiles(QPromise<QList<SearchHit>>& promise, const QString& root, const QStringList& paths,
                 const QRegularExpression& pattern, const SearchScope& scope, const std::atomic_bool* cancel) {
    const FileScope files(scope.directory, scope.mask);
    const bool absoluteDirectory = QDir::isAbsolutePath(scope.directory);
    QList<SearchHit> hits;
    const QDir rootDir(root);
    const int total = static_cast<int>(paths.size());
    promise.setProgressRange(0, total);
    int processed = 0;
    for (const QString& relative : paths) {
        if (cancel->load() || hits.size() >= ProjectSearch::kMaxHits) {
            break;
        }
        promise.setProgressValue(processed++);
        if (!files.contains(absoluteDirectory ? QDir::cleanPath(rootDir.filePath(relative)) : relative)) {
            continue;
        }
        const QString path = rootDir.filePath(relative);
        const auto buffer = scope.buffers.isEmpty() ? scope.buffers.cend() : scope.buffers.constFind(pathKey(path));
        QString content;
        QByteArray bytes;
        if (buffer != scope.buffers.cend()) {
            content = *buffer;
        } else {
            QFile file(path);
            if (file.size() > ProjectSearch::kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
                continue;
            }
            bytes = file.read(ProjectSearch::kMaxFileSize + 1);
            if (bytes.size() > ProjectSearch::kMaxFileSize || file.error() != QFile::NoError || looksBinary(bytes)) {
                continue;
            }
            content = QStringDecoder(QStringDecoder::Utf8).decode(bytes);
        }
        const int room = ProjectSearch::kMaxHits - static_cast<int>(hits.size());
        auto found = searchInText(content, pattern, room, scope.commentsOnly, cancel);
        if (!found.isEmpty() && scope.captureVersions && buffer == scope.buffers.cend()) {
            found.first().diskVersion = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        }
        for (SearchHit& hit : found) {
            hit.path = relative;
        }
        hits.append(std::move(found));
    }
    promise.setProgressValue(processed);
    promise.addResult(std::move(hits));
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

QList<SearchHit> searchInText(const QString& content, const QRegularExpression& pattern, int maxHits,
                              bool commentsOnly, const std::atomic_bool* cancel) {
    constexpr qsizetype kPreview = 200;
    constexpr qsizetype kContext = 60;
    QList<SearchHit> hits;
    int lineNumber = 0;
    qsizetype lineStart = 0;
    while (lineStart <= content.size() && hits.size() < maxHits) {
        if (cancel && cancel->load()) {
            return {};
        }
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
        const auto firstColumn = commentsOnly && it.hasNext() ? commentStart(line) : 0;
        while (it.hasNext() && hits.size() < maxHits) {
            if (cancel && cancel->load()) {
                return {};
            }
            const QRegularExpressionMatch match = it.next();
            if (match.capturedLength() == 0) {
                continue;
            }
            const int column = static_cast<int>(match.capturedStart());
            if (column < firstColumn) {
                continue;
            }
            // 壓縮的 JSON 單行可達數 MB，每個符合處只保留附近文字。導覽仍用原始欄位。
            // A minified line can span megabytes. Bound each preview and retain the original column.
            const auto start = std::clamp<qsizetype>(column - kContext, 0, std::max<qsizetype>(0, line.size() - kPreview));
            hits.append({QString(), lineNumber, column, static_cast<int>(match.capturedLength()),
                         line.mid(start, kPreview).toString()});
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
        watcher_->cancel();
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
}

void ProjectSearch::start(const QString& root, const QStringList& relativePaths, const QRegularExpression& pattern,
                          const SearchScope& scope) {
    cancel();
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<QList<SearchHit>>(this);
    BackgroundTasks::instance().watch(watcher_, title_.isEmpty() ? tr("Find in Files") : title_, [this, job = watcher_] {
        if (watcher_ == job) {
            cancel();
            emit cancelled();
        }
    });
    connect(watcher_, &QFutureWatcher<QList<SearchHit>>::finished, this, [this] {
        const QList<SearchHit> hits = watcher_->result();
        watcher_->deleteLater();
        watcher_ = nullptr;
        emit finished(hits, hits.size() >= kMaxHits);
    });
    const std::shared_ptr<std::atomic_bool> flag = cancel_;
    watcher_->setFuture(QtConcurrent::run([root, relativePaths, pattern, scope, flag](QPromise<QList<SearchHit>>& promise) {
        searchFiles(promise, root, relativePaths, pattern, scope, flag.get());
    }));
}

}  // namespace je
