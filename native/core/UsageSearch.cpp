#include "core/UsageSearch.h"

#include "core/BackgroundTasks.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QRegularExpression>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kMaxResults = 20000;
constexpr int kPreviewCharacters = 200;
constexpr qint64 kMaxSourceBytes = 4 * 1024 * 1024;

UsageKind classify(QStringView line, const LocationItem& item) {
    // references 回應不含存取類型。只按該行可見的語法提示分類，位置仍以伺服器為準。
    // References carry no access kind. Classify from local syntax hints without changing the server's locations.
    const auto trimmed = line.trimmed();
    if (trimmed.startsWith(u"import ") || trimmed.startsWith(u"from ") || trimmed.startsWith(u"#include")) {
        return UsageKind::Import;
    }
    const auto before = line.left(item.column).trimmed();
    if (before == u"def" || before == u"class" || before == u"async def" || before == u"function"
        || before == u"let" || before == u"var" || before == u"const") {
        return UsageKind::Declaration;
    }
    const auto after = line.mid(static_cast<qsizetype>(item.column) + item.length).trimmed();
    static const QRegularExpression compound(QStringLiteral(R"(^(?:[-+*/%&|^@]|//|\*\*|<<|>>)=)"));
    if (after.startsWith(u"++") || after.startsWith(u"--") || before.endsWith(u"++") || before.endsWith(u"--")
        || compound.matchView(after).hasMatch()) {
        return UsageKind::ReadWrite;
    }
    if ((after.startsWith(u'=') && !after.startsWith(u"==") && !after.startsWith(u"=>"))
        || after.startsWith(u":=") || before == u"for" || before == u"del") {
        return UsageKind::Write;
    }
    return UsageKind::Read;
}

class PythonContainers {
public:
    void visit(QStringView line) {
        const auto text = line.trimmed();
        if (text.isEmpty() || text.startsWith(u'#')) {
            return;
        }
        const auto indent = text.data() - line.data();
        while (!nesting_.isEmpty() && nesting_.last().first >= indent) {
            nesting_.removeLast();
        }
        if (!text.startsWith(u"def ") && !text.startsWith(u"class ") && !text.startsWith(u"async def ")) {
            return;
        }
        static const QRegularExpression declaration(QStringLiteral(R"(^(?:async\s+)?(?:def|class)\s+([^\s(:\[]+))"));
        const auto match = declaration.matchView(text);
        if (match.hasMatch() && nesting_.size() < 16) {
            nesting_.append({indent, match.captured(1).left(80)});
        }
    }

    QString label() const {
        QStringList names;
        for (const auto& entry : nesting_) {
            names.append(entry.second);
        }
        return names.join(u'.');
    }

private:
    QList<std::pair<qsizetype, QString>> nesting_;
};

QString sourceFor(const UsageRequest& request, const QString& key, const QString& path) {
    const auto buffer = request.buffers.constFind(key);
    if (buffer != request.buffers.constEnd()) {
        return *buffer;
    }
    QFile file(path);
    if (file.size() > kMaxSourceBytes || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = file.read(kMaxSourceBytes + 1);
    if (bytes.size() > kMaxSourceBytes || bytes.contains('\0')) {
        return {};
    }
    return QString::fromUtf8(bytes);
}

void fillPreviews(QList<LocationItem>& items, QList<int>& indices, const QString& source, const std::atomic_bool& cancel) {
    if (source.isEmpty() || indices.isEmpty()) {
        return;
    }
    const auto& path = items.at(indices.first()).path;
    const bool python = path.endsWith(".py", Qt::CaseInsensitive) || path.endsWith(".pyi", Qt::CaseInsensitive);
    std::sort(indices.begin(), indices.end(), [&items](int a, int b) { return items.at(a).line < items.at(b).line; });
    PythonContainers groups;
    qsizetype from = 0;
    int lineNumber = 0;
    qsizetype next = 0;
    while (from <= source.size() && next < indices.size() && !cancel.load(std::memory_order_relaxed)) {
        const qsizetype newline = source.indexOf(u'\n', from);
        const qsizetype end = newline < 0 ? source.size() : newline;
        const QStringView line = QStringView(source).sliced(from, end - from);
        if (python) {
            groups.visit(line);
        }
        while (next < indices.size() && items.at(indices.at(next)).line == lineNumber) {
            auto& item = items[indices.at(next++)];
            if (item.column > line.size()) {
                continue;
            }
            const auto begin = std::max(0, item.column - kPreviewCharacters / 2);
            item.preview = line.mid(begin, kPreviewCharacters).trimmed().toString();
            if (begin > 0) {
                item.preview.prepend(u'…');
            }
            if (begin + kPreviewCharacters < line.size()) {
                item.preview.append(u'…');
            }
            item.kind = classify(line, item);
            item.container = groups.label();
        }
        from = end + 1;
        ++lineNumber;
    }
}

}  // namespace

UsageResults collectUsages(const UsageRequest& request, const std::atomic_bool& cancel) {
    UsageResults results;
    if (cancel.load()) {
        return results;
    }
    const auto root = pathKey(request.root);
    const auto prefix = root.endsWith(u'/') ? root : root + u'/';
    const auto current = pathKey(request.currentPath);
    using Scope = UsageRequest::Scope;
    QHash<QString, QList<int>> grouped;
    const auto add = [&](const LspLocation& location) {
        const auto& start = location.range.start;
        if (location.path.isEmpty() || start.line < 0 || start.character < 0) {
            return;
        }
        const QString key = pathKey(location.path);
        if ((request.scope == Scope::CurrentFile && key != current)
            || (request.scope == Scope::OpenFiles && !request.buffers.contains(key))
            || (request.scope == Scope::Project && (root.isEmpty() || !key.startsWith(prefix)))) {
            return;
        }
        if (results.items.size() >= kMaxResults) {
            results.truncated = true;
            return;
        }
        const auto& end = location.range.end;
        const int length = end.line == start.line && end.character > start.character ? end.character - start.character : 0;
        grouped[key].append(static_cast<int>(results.items.size()));
        results.items.append({location.path, start.line, start.character, length, {}, UsageKind::Unknown, {}});
    };
    for (const auto& location : request.locations) {
        if (cancel.load() || results.truncated) {
            break;
        }
        add(location);
    }
    const auto raw = request.response.isArray() ? request.response.toArray() : QJsonArray{request.response};
    for (const auto& element : raw) {
        if (cancel.load() || results.truncated) {
            break;
        }
        for (const auto& location : parseLocations(element)) {
            add(location);
        }
    }
    // 逐檔讀取並釋放內容，不快取所有原始碼檔案，也不切割成整份行清單。
    // Read one file at a time and retain only requested lines, avoiding a full-project text cache.
    for (auto it = grouped.begin(); it != grouped.end(); ++it) {
        if (cancel.load()) {
            return {};
        }
        const QString path = results.items.at(it.value().first()).path;
        fillPreviews(results.items, it.value(), sourceFor(request, it.key(), path), cancel);
    }
    return results;
}

UsageSearch::UsageSearch(QObject* parent) : QObject(parent) {}

UsageSearch::~UsageSearch() {
    cancel();
}

void UsageSearch::cancel() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
    if (watcher_) {
        watcher_->disconnect(this);
        watcher_->cancel();
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
}

void UsageSearch::start(const UsageRequest& request, std::function<void(const UsageResults&)> receive) {
    cancel();
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<UsageResults>(this);
    BackgroundTasks::instance().watch(watcher_, tr("Loading usage previews…"), [this, token = cancel_] {
        if (cancel_ == token) {
            cancel();
            emit cancelled();
        }
    });
    connect(watcher_, &QFutureWatcherBase::finished, this, [this, token = cancel_, receive = std::move(receive)] {
        if (cancel_ != token) {
            return;
        }
        const auto results = watcher_->result();
        watcher_->deleteLater();
        watcher_ = nullptr;
        cancel_.reset();
        receive(results);
    });
    watcher_->setFuture(QtConcurrent::run([request, token = cancel_] { return collectUsages(request, *token); }));
}

}  // namespace je
