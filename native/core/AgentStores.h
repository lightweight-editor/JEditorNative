#pragma once

#include "core/AgentLogs.h"

namespace je {

/// 把紀錄放在 SQLite 資料庫裡的代理；一律唯讀 / The agents that keep their records in an SQLite database, which is only ever read.
bool isDatabase(LogFormat format);

/// @return 讀不到或讀到一半出錯時是 false / False when it cannot be read or stopped with an error.
bool usesInDatabase(const UsageSource& source, const QDateTime& from, QList<LoggedUse>& uses);
/// 最近的對話，新的在前 / The latest conversations, the newest first.
QList<LogHead> conversationsInDatabase(const UsageSource& source);
/// Antigravity 的所有對話，一次從它的摘要讀完；沒有標題也沒有預覽的是空的對話，不列。path 是摘要的檔案
/// Every conversation of Antigravity, read at once from its summaries at path. Those with neither a title nor a preview are empty and left out.
QList<LogHead> antigravityConversations(const QString& path);
/// 這個紀錄所屬的摘要檔案 / The file with the summaries that this log belongs to.
QString antigravitySummariesOf(const UsageSource& source);
LogPhase phaseInDatabase(const UsageSource& source, const QString& conversation);

/// Antigravity 的子代理各有自己的檔案，算在最上層的對話裡 / Antigravity's sub-agents have files of their own and count for the topmost conversation.
void addAntigravityParents(QList<UsageSource>& sources);

}  // namespace je
