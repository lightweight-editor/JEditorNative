#pragma once

#include "core/ReviewComments.h"

namespace je {

/// 同一個專案的讀寫共用版本，只在檢查點工作執行緒上使用。
/// One project shares a revision across reads and writes on the serial checkpoint worker.
class ReviewCommentFile final {
public:
    enum class Error { None, Read, Write, Conflict, TooLarge };

    struct Loaded {
        QList<ReviewComment> comments;
        int lastId = 0;
        Error error = Error::None;
        QString path;
    };

    struct Saved {
        QByteArray localCopy;
        Error error = Error::None;
    };

    Loaded load(const CheckpointStore& store);
    Saved save(const CheckpointStore& store, const QList<ReviewComment>& comments, int lastId);
    static QString message(Error error);

private:
    Error replace(const CheckpointStore& store, const QByteArray& json);
    QByteArray revision_;
};

}  // namespace je
