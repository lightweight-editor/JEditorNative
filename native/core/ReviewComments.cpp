#include "core/ReviewComments.h"

#include "core/ReviewCommentFile.h"

#include <QCoreApplication>
#include <QHash>
#include <QPointer>
#include <QUuid>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kMaxCodeChars = 300;
constexpr int kMaxCodeLines = 20;

/// 留住足夠找回位置的內容 / Keeps enough of the content to find the place again.
QString shortened(const QString& code) {
    QStringList lines = code.split(u'\n').mid(0, kMaxCodeLines);
    for (QString& line : lines) {
        line.truncate(kMaxCodeChars);
    }
    return lines.join(u'\n');
}

/// 內容和 code 相同、離 expected 最近的一行 / The line nearest to expected whose content is code.
std::optional<int> nearestLine(const QStringList& lines, const QString& code, qint64 expected) {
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
        const std::optional<int> left = code.at(i).trimmed().isEmpty() ? std::nullopt : nearestLine(lines, code.at(i), qint64(comment.line) + i);
        if (left) {
            return std::max(1, *left - i);
        }
    }
    return std::nullopt;
}

QString commentPlace(const ReviewComment& comment) {
    const QString place = QStringLiteral("%1:%2").arg(comment.path).arg(comment.line);
    return comment.lines > 1 && !comment.deletedLine ? place + QStringLiteral("-%1").arg(qint64(comment.line) + comment.lines - 1) : place;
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
    loaded_ = loading_ = saving_ = readable_ = false;
    file_.reset();
    storageError_.clear();
    storagePath_.clear();
    localCopy_.clear();
    emit storageChanged();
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
    file_ = std::make_shared<ReviewCommentFile>();
    auto loaded = std::make_shared<ReviewCommentFile::Loaded>();
    queue_->run(this, [loaded, file = file_](const CheckpointStore& store, const QString&) {
        *loaded = file->load(store);
    }, [this, loaded, generation = generation_] {
        if (generation != generation_) {
            return;
        }
        comments_ = loaded->comments;
        lastId_ = loaded->lastId;
        loaded_ = true;
        loading_ = false;
        readable_ = loaded->error == ReviewCommentFile::Error::None;
        storageError_ = ReviewCommentFile::message(loaded->error);
        storagePath_ = loaded->path;
        emit storageChanged();
        if (!readable_) {
            emit problem(storageError_);
        }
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

void ReviewCommentStore::retry() {
    if (busy() || storageError_.isEmpty()) {
        return;
    }
    if (readable_) {
        persist({});
    } else {
        loaded_ = false;
        whenLoaded(this, [] {});
        emit storageChanged();
    }
}

void ReviewCommentStore::save(std::function<void(bool)> done) {
    persist(std::move(done));
    emit changed();
}

void ReviewCommentStore::persist(std::function<void(bool)> done) {
    auto result = std::make_shared<ReviewCommentFile::Saved>();
    const auto number = ++writeNumber_;
    saving_ = true;
    if (!storageError_.isEmpty()) {
        emit storageChanged();
    }
    queue_->keep([result, file = file_, comments = comments_, lastId = lastId_](const CheckpointStore& store, const QString&) {
        *result = file->save(store, comments, lastId);
    }, this, [this, result, number, generation = generation_, done = std::move(done)] {
        if (generation != generation_) {
            return;
        }
        // 連續寫入時只有最後一次能更新可複製的內容 / Only the latest write can replace the user's recovery copy.
        if (number == writeNumber_) {
            saving_ = false;
            localCopy_ = result->localCopy;
            storageError_ = ReviewCommentFile::message(result->error);
            emit storageChanged();
            if (!storageError_.isEmpty()) {
                emit problem(storageError_);
            }
        }
        if (done) {
            done(result->error == ReviewCommentFile::Error::None);
        }
    });
}

int ReviewCommentStore::issueId() {
    if (!readable_) {
        emit problem(storageError_);
        return 0;
    }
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

void ReviewCommentStore::setHandled(int id, bool isHandled, const QString& note, std::function<void(bool)> saved) {
    for (ReviewComment& comment : comments_) {
        if (comment.id == id) {
            if (comment.handled == isHandled && comment.note == note) {
                // 重送時仍核對儲存結果，只通知一次 / Verify the write on retry without another notification.
                if (saved) {
                    persist(std::move(saved));
                }
                return;
            }
            if (comment.handled && !isHandled) {
                comment.replyRevision = QUuid::createUuid().toString(QUuid::WithoutBraces);
            }
            comment.handled = isHandled;
            comment.note = note;
            const ReviewComment copy = comment;
            save(std::move(saved));
            if (isHandled) {
                emit handled(copy);
            }
            return;
        }
    }
    if (saved) {
        saved(false);
    }
}

void ReviewCommentStore::removeHandled(const QList<ReviewComment>& reviewed) {
    // 別讓審查完成時的清理移除尚未存好的回覆 / Finishing a review must preserve the recovery copy of unsaved replies.
    if (!storageError_.isEmpty()) {
        return;
    }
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
