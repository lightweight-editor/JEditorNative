#pragma once

#include "core/LocalHistory.h"

#include <QDialog>
#include <QList>

#include <functional>

class QListWidget;

namespace je {

/// PyCharm 的 Local History › Show History：一個檔案的本機版本，可和目前內容比較、還原或加標籤。
/// PyCharm's Local History › Show History: a file's local revisions, to compare with the current
/// content, revert to, or label.
class LocalHistoryDialog : public QDialog {
    Q_OBJECT

public:
    /// currentText 取得目前內容（開著的編輯器或磁碟）；revert 把選的版本寫回。
    /// currentText gives the current content (the open editor or the disk); revert writes a revision back.
    LocalHistoryDialog(LocalHistory* history, const QString& filePath, std::function<QString()> currentText,
                       std::function<void(const QByteArray&)> revert, QWidget* parent = nullptr);

private:
    void populate();
    const HistoryRevision* selected() const;
    void showDiff();
    void revertSelected();
    void putLabel();

    LocalHistory* history_;
    QString filePath_;
    std::function<QString()> currentText_;
    std::function<void(const QByteArray&)> revert_;
    QListWidget* list_;
    QList<HistoryRevision> revisions_;
};

}  // namespace je
