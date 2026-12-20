#pragma once

#include "core/Requirements.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;

namespace je {

/// PyCharm 的 Sync Python Requirements 對話框：需求檔、版本寫法（==、>=、~= 或不寫版本）、移除用不到的需求、
/// 保留符合已安裝版本的既有條件。
/// PyCharm's Sync Python Requirements dialog: the requirements file, how versions are written (==, >=, ~= or none),
/// removing unused requirements and keeping existing specifiers that match the installed version.
class SyncRequirementsDialog : public QDialog {
    Q_OBJECT

public:
    SyncRequirementsDialog(const QString& path, const SyncOptions& options, QWidget* parent = nullptr);

    QString path() const;
    SyncOptions options() const;

private:
    void browse();

    QLineEdit* path_;
    QComboBox* policy_;
    QCheckBox* removeUnused_;
    QCheckBox* keepExisting_;
};

}  // namespace je
