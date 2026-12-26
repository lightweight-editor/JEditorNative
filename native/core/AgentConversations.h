#pragma once

#include "core/AgentLogs.h"

#include <QHash>
#include <QList>
#include <QString>

#include <atomic>

namespace je {

/// 以前和代理的一段對話 / An earlier conversation with an agent.
struct PastConversation {
    QString agent;
    /// 和用量的 UsageRow::conversation 相同 / The same as UsageRow::conversation.
    QString conversation;
    /// 代理接續時要的完整代號 / The complete id that the agent wants for going on with it.
    QString resumeId;
    /// 當時的資料夾；大部分的代理只能在同一個資料夾接續 / The folder it took place in. Most agents can only go on in the same one.
    QString folder;
    /// 代理取的標題，沒有的話是第一句話；只顯示，不保存 / The agent's title, or the first thing that was said. Shown only, never stored.
    QString title;
    qint64 modified = 0;

    bool operator==(const PastConversation&) const = default;
};

/// 接續這段對話的指令；代理做不到或代號不對時是空的
/// The command that goes on with this conversation, or nothing when the agent cannot do that or the id is not one.
QString resumeCommand(const QString& agent, const QString& id);

/// 代理最後說的話的開頭；還看不出來的格式是空的。只顯示，不保存。會讀磁碟，只能在工作執行緒呼叫。
/// The start of the last thing the agent said, or nothing for formats that are not read for it. Shown only, never stored. Reads the disk:
/// workers only.
QString lastAnswer(const UsageSource& source);

/// 列出以前的對話。會讀磁碟，只能在工作執行緒呼叫；看過的檔案沒有變就不再讀。
/// Lists earlier conversations. Reads the disk, so call it on a worker only. A file that has not changed is not read again.
class ConversationReader {
public:
    static constexpr int kMaxListed = 300;

    explicit ConversationReader(UsageFolders folders) : folders_(std::move(folders)) {}
    /// 新的在前。root 不是空的時只要這個專案的 / The newest first, only those of the project at root unless that is empty.
    QList<PastConversation> read(const QString& root, const std::atomic_bool& cancelled);

private:
    struct Known {
        qint64 modified = -1;
        qint64 size = -1;
        QList<PastConversation> conversations;
    };

    UsageFolders folders_;
    QHash<QString, Known> known_;
};

}  // namespace je
