#pragma once

#include "core/Checkpoints.h"
#include "core/HandoffPackage.h"

#include <QMap>

namespace je {

struct AnchorCandidate {
    QString path;
    int line = 0;
    int lines = 0;
};

QList<AnchorCandidate> resolveAnchor(const PackageItem& item, const QString& verifiedTree, const QString& source,
                                    const QMap<QString, QString>& local);

struct AnchorSearch {
    QString tree;
    bool matchedSource = false;
    bool truncated = false;
    QList<AnchorCandidate> candidates;
    QMap<QString, QString> files;
};

/// 兩個資料夾都由人選定，只有在背景執行。檔案內的版本與路徑只能用來查表。
/// Workers only. Both roots are user-selected. Package paths and versions are lookup keys only.
AnchorSearch searchAnchors(const PackageItem& item, const CheckpointStore& destination, const QString& sourceRoot,
                           const QString& localPath);

}  // namespace je
