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

/// 沒有視窗維護記憶體裡的副本，每次都要從磁碟讀取最新一輪。
/// With no window tracking edits in memory, read the latest round from disk for every call.
QJsonObject mcpDiskReview(const CheckpointStore& store, const QString& name, const QJsonObject& arguments);

}  // namespace je
