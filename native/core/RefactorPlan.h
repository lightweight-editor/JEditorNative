#pragma once

#include "core/RopeBridge.h"

#include <atomic>
#include <memory>

namespace je {

/// 套用前的快照只含資料，不帶編輯器指標。開著的文件只能透過可復原的編輯來改。
/// A commit carries values only. The worker verifies open documents but leaves writes to their undo stack.
struct RefactorPlan {
    QString root;
    QString source;
    RefactorResult changes;
    QHash<QString, QString> buffers;
};

struct RefactorJournal;
struct RefactorCommit {
    enum class State { Applied, Cancelled, Conflict, Partial };
    State state = State::Conflict;
    QString path;
    std::shared_ptr<const RefactorJournal> journal;
};

/// 只從工作執行緒呼叫。先檢查整份計畫，再逐項核對與提交。衝突時不覆蓋第三方修改。
/// Workers check the whole plan before starting, then each item before commit. Conflicts preserve outside edits.
RefactorCommit commitRefactoring(const RefactorPlan& plan, const std::atomic_bool& cancel);
bool revertRefactoring(const RefactorCommit& commit);

/// 選取的項目必須在專案內，路徑中不得包含連結。 / The whole project-relative path must be link-free.
bool refactorPathAllowed(const QString& root, const QString& path);

}  // namespace je
