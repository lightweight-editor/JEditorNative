#pragma once

#include "core/HandoffReply.h"

namespace je {

struct ReplyChecklist {
    SourceRef source;
    SourceRef next;
    QList<SourceRef> replies;
    QMap<QString, QString> pairs;
    QMap<QString, QString> pending;
    QString selected;
    int filter = 0;
    bool operator==(const ReplyChecklist&) const = default;
};

QByteArray encodeChecklist(const ReplyChecklist& list, bool includeText = false);
std::optional<ReplyChecklist> decodeChecklist(const QByteArray& bytes);
bool checklistMatches(const ReplyChecklist& list, const HandoffPackage& source, const HandoffPackage* next);

}  // namespace je
