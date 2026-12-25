#pragma once

#include "core/AgentLogs.h"

namespace je {

/// 把紀錄放在 SQLite 資料庫裡的代理；一律唯讀 / The agents that keep their records in an SQLite database, which is only ever read.
bool isDatabase(LogFormat format);

/// @return 讀不到或讀到一半出錯時是 false / False when it cannot be read or stopped with an error.
bool usesInDatabase(const UsageSource& source, const QDateTime& from, QList<LoggedUse>& uses);
/// 最近的對話，新的在前 / The latest conversations, the newest first.
QList<LogHead> conversationsInDatabase(const UsageSource& source);
LogPhase phaseInDatabase(const UsageSource& source, const QString& conversation);

/// Antigravity 的子代理各有自己的檔案，算在最上層的對話裡 / Antigravity's sub-agents have files of their own and count for the topmost conversation.
void addAntigravityParents(QList<UsageSource>& sources);

}  // namespace je
