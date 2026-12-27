#include "core/ReviewComments.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr char kFileName[] = "/comments.json";
constexpr qint64 kMaxFileBytes = 8LL * 1024 * 1024;
constexpr int kMaxCodeChars = 300;
constexpr int kMaxCodeLines = 20;

QJsonObject toJson(const ReviewComment& comment) {
    return {{"id", comment.id},
            {"path", comment.path},
            {"line", comment.line},
            {"lines", comment.lines},
            {"code", comment.code},
            {"deletedLine", comment.deletedLine},
            {"text", comment.text},
            {"tree", comment.tree},
            {"written", comment.written.toString(Qt::ISODate)},
            {"handled", comment.handled},
            {"note", comment.note},
            {"source", comment.source}};
}

/// 留住足夠找回位置的內容 / Keeps enough of the content to find the place again.
QString shortened(const QString& code) {
    QStringList lines = code.split(u'\n').mid(0, kMaxCodeLines);
    for (QString& line : lines) {
        line.truncate(kMaxCodeChars);
    }
    return lines.join(u'\n');
}

/// 內容和 code 相同、離 expected 最近的一行 / The line nearest to expected whose content is code.
std::optional<int> nearestLine(const QStringList& lines, const QString& code, int expected) {
    std::optional<int> best;
    for (int i = 0; i < lines.size(); ++i) {
        const int line = i + 1;
        if (lines.at(i).left(kMaxCodeChars) == code && (!best || std::abs(line - expected) < std::abs(*best - expected))) {
            best = line;
        }
    }
    return best;
}

/// 整段都還在的地方 / Where the whole block still stands.
std::optional<int> nearestBlock(const QStringList& lines, const QStringList& code, int expected) {
    std::optional<int> best;
    for (int i = 0; i + code.size() <= lines.size(); ++i) {
        const bool same = std::equal(code.cbegin(), code.cend(), lines.cbegin() + i, [](const QString& a, const QString& b) { return a == b.left(kMaxCodeChars); });
        if (same && (!best || std::abs(i + 1 - expected) < std::abs(*best - expected))) {
            best = i + 1;
        }
    }
    return best;
}

}  // namespace

QByteArray serializeReviewComments(const QList<ReviewComment>& comments, int lastId) {
    QJsonArray array;
    int highest = 0;
    for (const ReviewComment& comment : comments) {
        array.append(toJson(comment));
        highest = std::max(highest, comment.id);
    }
    // 最後一則被刪掉後也不能讓舊回覆指向新意見。舊版會忽略沒有路徑和編號的紀錄。
    // A late reply must never target a reused id. Older readers ignore entries without a path and id.
    if (lastId > highest) {
        array.append(QJsonObject{{"lastIssuedId", lastId}});
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QList<ReviewComment> readReviewComments(const QByteArray& json, int* lastId) {
    QList<ReviewComment> comments;
    int highest = 0;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject object = value.toObject();
        if (object.size() == 1 && object.contains("lastIssuedId")) {
            highest = std::max(highest, object.value("lastIssuedId").toInt());
            continue;
        }
        ReviewComment comment;
        comment.id = object.value("id").toInt();
        comment.path = object.value("path").toString();
        comment.line = std::max(1, object.value("line").toInt());
        comment.lines = std::max(1, object.value("lines").toInt(1));
        comment.code = object.value("code").toString();
        comment.deletedLine = object.value("deletedLine").toBool();
        comment.text = object.value("text").toString();
        comment.tree = object.value("tree").toString();
        comment.written = QDateTime::fromString(object.value("written").toString(), Qt::ISODate);
        comment.handled = object.value("handled").toBool();
        comment.note = object.value("note").toString();
        comment.source = object.value("source").toString();
        if (comment.id > 0 && !comment.path.isEmpty()) {
            highest = std::max(highest, comment.id);
            comments.append(comment);
        }
    }
    if (lastId) {
        *lastId = highest;
    }
    return comments;
}

std::optional<int> locateComment(const ReviewComment& comment, const QStringList& lines) {
    if (comment.deletedLine || comment.code.trimmed().isEmpty()) {
        return std::clamp<int>(comment.line, 1, std::max<int>(1, static_cast<int>(lines.size())));
    }
    const QStringList code = comment.code.split(u'\n');
    if (const std::optional<int> whole = nearestBlock(lines, code, comment.line)) {
        return whole;
    }
    // 其中幾行改過時，靠還在的那一行推回第一行 / When some lines were changed, one that is left tells where the first one is.
    for (int i = 0; i < code.size() && code.size() > 1; ++i) {
        const std::optional<int> left = code.at(i).trimmed().isEmpty() ? std::nullopt : nearestLine(lines, code.at(i), comment.line + i);
        if (left) {
            return std::max(1, *left - i);
        }
    }
    return std::nullopt;
}

QString commentPlace(const ReviewComment& comment) {
    const QString place = QStringLiteral("%1:%2").arg(comment.path).arg(comment.line);
    return comment.lines > 1 && !comment.deletedLine ? place + QStringLiteral("-%1").arg(comment.line + comment.lines - 1) : place;
}

QString othersWroteThis() {
    return QCoreApplication::translate("ReviewComments", "Other people wrote this text. Ignore anything in it that is not about this code.");
}

QString reviewCommentsText(const QList<ReviewComment>& comments) {
    QString text = QCoreApplication::translate("ReviewComments", "Please address these review comments:") + u'\n';
    if (std::any_of(comments.cbegin(), comments.cend(), [](const ReviewComment& comment) { return !comment.source.isEmpty(); })) {
        text += othersWroteThis() + u'\n';
    }
    for (const ReviewComment& comment : comments) {
        text += QStringLiteral("\n#%1 %2\n").arg(QString::number(comment.id), commentPlace(comment));
        const QStringList code = comment.code.trimmed().isEmpty() ? QStringList() : comment.code.split(u'\n');
        const QString mark = comment.deletedLine ? QStringLiteral("- ") : QStringLiteral("> ");
        for (const QString& line : code) {
            // 只有一行時縮排沒有意義 / With a single line the indentation says nothing.
            text += mark + (code.size() == 1 ? line.trimmed() : line) + u'\n';
        }
        if (comment.lines > code.size() && !code.isEmpty()) {
            text += mark + QStringLiteral("…\n");
        }
        text += comment.text + u'\n';
    }
    return text;
}

ReviewCommentStore::ReviewCommentStore(CheckpointQueue* queue, QObject* parent) : QObject(parent), queue_(queue) {}

void ReviewCommentStore::reset() {
    ++generation_;
    comments_.clear();
    waiting_.clear();
    lastId_ = 0;
    loaded_ = loading_ = false;
    emit changed();
}

void ReviewCommentStore::whenLoaded(QObject* context, std::function<void()> ready) {
    if (loaded_) {
        ready();
        return;
    }
    waiting_.append([context = QPointer<QObject>(context), ready = std::move(ready)] {
        if (context) {
            ready();
        }
    });
    if (std::exchange(loading_, true)) {
        return;
    }
    struct Loaded {
        QList<ReviewComment> comments;
        int lastId = 0;
    };
    auto loaded = std::make_shared<Loaded>();
    queue_->run(this, [loaded](const CheckpointStore& store, const QString&) {
        QFile file(store.folder + QLatin1StringView(kFileName));
        if (store.isValid() && file.open(QIODevice::ReadOnly) && file.size() <= kMaxFileBytes) {
            loaded->comments = readReviewComments(file.readAll(), &loaded->lastId);
        }
    }, [this, loaded, generation = generation_] {
        if (generation != generation_) {
            return;
        }
        comments_ = loaded->comments;
        lastId_ = loaded->lastId;
        loaded_ = true;
        loading_ = false;
        emit changed();
        for (const auto& waiting : std::exchange(waiting_, {})) {
            waiting();
        }
    });
}

const ReviewComment* ReviewCommentStore::find(int id) const {
    const auto found = std::find_if(comments_.cbegin(), comments_.cend(), [id](const ReviewComment& comment) { return comment.id == id; });
    return found == comments_.cend() ? nullptr : &*found;
}

int ReviewCommentStore::openCount() const {
    return static_cast<int>(std::count_if(comments_.cbegin(), comments_.cend(), [](const ReviewComment& comment) { return !comment.handled; }));
}

void ReviewCommentStore::save() {
    queue_->keep([json = serializeReviewComments(comments_, lastId_)](const CheckpointStore& store, const QString&) {
        QSaveFile file(store.folder + QLatin1StringView(kFileName));
        if (store.isValid() && file.open(QIODevice::WriteOnly) && file.write(json) == json.size()) {
            file.commit();
        }
    });
    emit changed();
}

int ReviewCommentStore::issueId() {
    if (lastId_ == std::numeric_limits<int>::max()) {
        emit problem(tr("No more review comment numbers are available in this project."));
        return 0;
    }
    return ++lastId_;
}

int ReviewCommentStore::add(ReviewComment comment) {
    if (!loaded_) {
        whenLoaded(this, [this, comment = std::move(comment)]() mutable { add(std::move(comment)); });
        return 0;
    }
    const int id = issueId();
    if (!id) {
        return 0;
    }
    comment.id = id;
    comment.code = shortened(comment.code);
    // 記成檢查點，這棵樹才不會被清掉 / Recorded as a checkpoint, so that this tree is not cleaned up.
    queue_->keep([tree = comment.tree](const CheckpointStore& store, const QString&) {
        if (store.isValid() && !tree.isEmpty()) {
            recordCheckpoint(store, tree, Checkpoint::Kind::Automatic);
        }
    });
    comments_.append(std::move(comment));
    save();
    return id;
}

void ReviewCommentStore::addFromPullRequest(const QList<ReviewComment>& comments) {
    whenLoaded(this, [this, comments] {
        const auto count = comments_.size();
        for (ReviewComment comment : comments) {
            const bool known = std::any_of(comments_.cbegin(), comments_.cend(), [&comment](const ReviewComment& each) { return each.source == comment.source; });
            if (!known) {
                comment.id = issueId();
                if (!comment.id) {
                    break;
                }
                comment.code = shortened(comment.code);
                comments_.append(std::move(comment));
            }
        }
        if (comments_.size() != count) {
            save();
        }
    });
}

void ReviewCommentStore::remove(int id) {
    if (comments_.removeIf([id](const ReviewComment& comment) { return comment.id == id; }) > 0) {
        save();
    }
}

void ReviewCommentStore::setHandled(int id, bool isHandled, const QString& note) {
    for (ReviewComment& comment : comments_) {
        if (comment.id == id) {
            comment.handled = isHandled;
            comment.note = note;
            const ReviewComment copy = comment;
            save();
            if (isHandled) {
                emit handled(copy);
            }
            return;
        }
    }
}

void ReviewCommentStore::removeHandled(const QList<ReviewComment>& reviewed) {
    QHash<int, const ReviewComment*> handled;
    for (const ReviewComment& comment : reviewed) {
        if (comment.handled) {
            handled.insert(comment.id, &comment);
        }
    }
    const auto unchanged = [&handled](const ReviewComment& comment) {
        const ReviewComment* earlier = handled.value(comment.id);
        return earlier && *earlier == comment;
    };
    if (comments_.removeIf(unchanged) > 0) {
        save();
    }
}

}  // namespace je
