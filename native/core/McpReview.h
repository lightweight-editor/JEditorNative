#pragma once

#include "core/ReviewComments.h"

#include <QJsonObject>

namespace je {

QJsonObject mcpReviewComments(const CheckpointStore& store, const QList<ReviewComment>& comments);

struct McpCommentReply {
    explicit McpCommentReply(const QJsonObject& arguments);
    QString refusal(const ReviewComment* comment) const;

    int id;
    QString note;
    QJsonValue revision;
};

/// 其他程序可能已更新審查回合，讀取或回覆意見前要重新載入。
/// Another process may have updated the review round. Reload it before reading or answering comments.
QJsonObject mcpDiskReview(const CheckpointStore& store, const QString& name, const QJsonObject& arguments);

}  // namespace je
