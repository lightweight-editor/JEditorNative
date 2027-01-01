#pragma once

#include "core/HandoffPackage.h"

#include <QMap>
#include <atomic>

namespace je {

struct SourceRef {
    QString id;
    QByteArray digest;
    bool operator==(const SourceRef&) const = default;
};

enum class ReplyState { Unanswered, Changed, Unneeded, Clarify, Blocked };

struct ReplyItem {
    QString id;
    ReplyState state = ReplyState::Unanswered;
    QString note;
    QString path = {};
    int line = 0;
    int lines = 0;
    QString node = {};
    QString observation = {};
    bool operator==(const ReplyItem&) const = default;
};

struct ReplySheet {
    static constexpr int kLimit = 8;
    static constexpr int kText = 2048;
    QString id;
    SourceRef source;
    QString previous = {};
    QString label = {};
    QString tree = {};
    QList<ReplyItem> items;
    bool operator==(const ReplySheet&) const = default;
};

struct ReplyRead {
    std::optional<ReplySheet> sheet;
    QString error;
    QSet<QString> missing;
};

SourceRef reference(const HandoffPackage& package);
SourceRef reference(const ReplySheet& reply);
QByteArray encodeReply(const ReplySheet& reply);
ReplyRead decodeReply(const QByteArray& bytes);
ReplyRead loadReply(const QString& path, const QString& project);
QString replyMismatch(const HandoffPackage& source, const ReplySheet& sheet);
QString revisionError(const QList<ReplySheet>& replies);
QByteArray readCopy(const QString& path);
QString saveNewCopy(const QString& path, const QByteArray& bytes);
QString savePendingCopy(const QString& path, const QByteArray& bytes, const std::atomic_bool& cancelled);

struct Claim {
    SourceRef ref;
    ReplyItem item;
    bool missing = false;
    bool collision = false;
    bool superseded = false;
    bool operator==(const Claim&) const = default;
};

struct ReplyRow {
    PackageItem original;
    QList<Claim> answers;
    bool conflict = false;
    bool versions = false;
    bool operator==(const ReplyRow&) const = default;
};

QList<ReplyRow> compareReplies(const HandoffPackage& source, const QList<ReplySheet>& replies);

struct VersionCandidate {
    QString id;
    bool same;
    bool moved;
    bool location;
    bool node;
    bool link;
};

QMap<QString, QList<VersionCandidate>> versionCandidates(const HandoffPackage& original, const HandoffPackage& next);

}  // namespace je
