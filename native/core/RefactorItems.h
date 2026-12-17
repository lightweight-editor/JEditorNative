#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

#include <atomic>
#include <optional>

namespace je {

/// 複製和安全刪除共用的來源版本。空值代表資料夾，檔案使用內容的 SHA-256。
/// Copy and Safe Delete share a source revision. Empty values represent folders. Files carry SHA-256 hashes.
struct RefactorItem {
    QString root;
    QString path;
    QHash<QString, QByteArray> entries;
    bool directory = false;
    bool operator==(const RefactorItem&) const = default;
};

std::optional<RefactorItem> inspectRefactorItem(const QString& root, const QString& path, const std::atomic_bool& cancel);
bool trashRefactorItem(const RefactorItem& item, const std::atomic_bool& cancel);
bool copyRefactorItem(const QString& root, const QString& path, const QString& target, const std::atomic_bool& cancel);

}  // namespace je
