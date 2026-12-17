#pragma once

#include "core/GitParse.h"

#include <QProcessEnvironment>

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
