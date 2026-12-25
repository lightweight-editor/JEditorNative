#include "core/ReviewComments.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr char kFileName[] = "/comments.json";
constexpr qint64 kMaxFileBytes = 8LL * 1024 * 1024;
constexpr int kMaxCodeChars = 300;

QJsonObject toJson(const ReviewComment& comment) {
    return {{"id", comment.id},
            {"path", comment.path},
            {"line", comment.line},
            {"code", comment.code},
            {"deletedLine", comment.deletedLine},
            {"text", comment.text},
            {"tree", comment.tree},
            {"written", comment.written.toString(Qt::ISODate)},
            {"handled", comment.handled},
            {"note", comment.note}};
}

}  // namespace

QByteArray serializeReviewComments(const QList<ReviewComment>& comments) {
    QJsonArray array;
    for (const ReviewComment& comment : comments) {
        array.append(toJson(comment));
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QList<ReviewComment> readReviewComments(const QByteArray& json) {
    QList<ReviewComment> comments;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject object = value.toObject();
        ReviewComment comment;
        comment.id = object.value("id").toInt();
        comment.path = object.value("path").toString();
        comment.line = std::max(1, object.value("line").toInt());
        comment.code = object.value("code").toString();
        comment.deletedLine = object.value("deletedLine").toBool();
        comment.text = object.value("text").toString();
        comment.tree = object.value("tree").toString();
        comment.written = QDateTime::fromString(object.value("written").toString(), Qt::ISODate);
        comment.handled = object.value("handled").toBool();
        comment.note = object.value("note").toString();
        if (comment.id > 0 && !comment.path.isEmpty()) {
            comments.append(comment);
        }
    }
    return comments;
}

std::optional<int> locateComment(const ReviewComment& comment, const QStringList& lines) {
    if (comment.deletedLine || comment.code.trimmed().isEmpty()) {
        return std::clamp<int>(comment.line, 1, std::max<int>(1, static_cast<int>(lines.size())));
    }
    // 同樣內容的行裡，選離原來位置最近的 / Of the lines with the same content, the one nearest the old place.
    std::optional<int> best;
    for (int i = 0; i < lines.size(); ++i) {
        const int line = i + 1;
        if (lines.at(i).left(kMaxCodeChars) == comment.code && (!best || std::abs(line - comment.line) < std::abs(*best - comment.line))) {
            best = line;
        }
    }
    return best;
}

QString reviewCommentsText(const QList<ReviewComment>& comments) {
    QString text = QCoreApplication::translate("ReviewComments", "Please address these review comments:") + u'\n';
    for (const ReviewComment& comment : comments) {
        text += QStringLiteral("\n#%1 %2:%3\n").arg(comment.id).arg(comment.path).arg(comment.line);
        if (!comment.code.trimmed().isEmpty()) {
            text += (comment.deletedLine ? QStringLiteral("- ") : QStringLiteral("> ")) + comment.code.trimmed() + u'\n';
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
    nextId_ = 1;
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
    auto comments = std::make_shared<QList<ReviewComment>>();
    queue_->run(this, [comments](const CheckpointStore& store, const QString&) {
        QFile file(store.folder + QLatin1StringView(kFileName));
        if (store.isValid() && file.open(QIODevice::ReadOnly) && file.size() <= kMaxFileBytes) {
            *comments = readReviewComments(file.readAll());
        }
    }, [this, comments, generation = generation_] {
        if (generation != generation_) {
            return;
        }
        comments_ = *comments;
        for (const ReviewComment& comment : std::as_const(comments_)) {
            nextId_ = std::max(nextId_, comment.id + 1);
        }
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
    queue_->run(nullptr, [json = serializeReviewComments(comments_)](const CheckpointStore& store, const QString&) {
        QSaveFile file(store.folder + QLatin1StringView(kFileName));
        if (store.isValid() && file.open(QIODevice::WriteOnly) && file.write(json) == json.size()) {
            file.commit();
        }
    });
    emit changed();
}

void ReviewCommentStore::add(ReviewComment comment) {
    whenLoaded(this, [this, comment = std::move(comment)]() mutable {
        comment.id = nextId_++;
        comment.code = comment.code.left(kMaxCodeChars);
        // 記成檢查點，這棵樹才不會被清掉 / Recorded as a checkpoint, so that this tree is not cleaned up.
        queue_->run(nullptr, [tree = comment.tree](const CheckpointStore& store, const QString&) {
            if (store.isValid() && !tree.isEmpty()) {
                recordCheckpoint(store, tree, Checkpoint::Kind::Automatic);
            }
        });
        comments_.append(std::move(comment));
        save();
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

void ReviewCommentStore::removeHandled() {
    if (comments_.removeIf([](const ReviewComment& comment) { return comment.handled; }) > 0) {
        save();
    }
}

}  // namespace je
