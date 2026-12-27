#pragma once

#include "core/GitParse.h"

#include <QProcessEnvironment>
#include <QReadWriteLock>

#include <atomic>
#include <memory>

namespace je {

struct GitContext {
    QString executable;
    QString root;
    QString gitDir;
    QProcessEnvironment environment;
    std::shared_ptr<std::atomic_bool> cancelled;
};

struct GitOutput {
    bool ok = false;
    QByteArray data;
    QString error;
};

/// Git 子程序使用目錄時共用，移除工作樹時獨占。持有鎖的期間要保留這個指標。
/// Shared while a Git process uses the folder, exclusive for removal. Keep the pointer until the lock is released.
std::shared_ptr<QReadWriteLock> gitFolderAccess(const QString& folder);

/// 僅限背景工作使用。每次呼叫都有自己的執行目錄及環境，不更動應用程式或其他倉庫。
/// Worker threads only. Keep the working directory and environment private to each invocation.
GitOutput runGitWorker(const GitContext& context, const QStringList& arguments, const QByteArray& input = {},
                       int maxBytes = 16 * 1024 * 1024);

struct GitSnapshot {
    GitStatus status;
    GitOperation operation = GitOperation::None;
    QString error;
};

GitSnapshot readGitSnapshot(const GitContext& context);

}  // namespace je
