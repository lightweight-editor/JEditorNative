#pragma once

#include "core/GitWorker.h"

namespace je {

struct AffectedFiles {
    QStringList labels;
    QStringList paths;
    QStringList oldPaths;
    QString error;
};

/// 即使歷史由單一檔案開啟，查詢時也不附路徑條件。
/// Always query the entire revision, even when opening history from a single file.
AffectedFiles readAffectedFiles(const GitContext& context, const QString& hash);

}  // namespace je
