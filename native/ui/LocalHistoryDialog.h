#pragma once

#include "core/LocalHistory.h"

#include <QDialog>
#include <QList>

#include <functional>

class QListWidget;
class QPushButton;

namespace je {

/// PyCharm 的 Local History › Show History：一個檔案的本機版本，可和目前內容比較、還原或加標籤。
/// PyCharm's Local History › Show History: a file's local revisions, to compare with the current
/// content, revert to, or label.
class LocalHistoryDialog : public QDialog {
    Q_OBJECT

public:
    /// currentText 取得目前內容（開著的編輯器或磁碟）；revert 把選的版本寫回。
    /// currentText gives the current content (the open editor or the disk); revert writes a revision back.
    LocalHistoryDialog(LocalHistory* history, const QString& filePath, std::function<std::optional<QString>()> currentText,
                       std::function<void(const HistoryTexts&)> revert, QWidget* parent = nullptr);

    /// 載入後選取這個時間的版本（Recent Changes 開啟某一筆時）/ Select the revision at this time once loaded,
    /// as when Recent Changes opens an entry.
    void selectRevision(const QDateTime& time);

private:
    void populate();
    void appendRows();
    void setBusy(bool busy);
    void loadSelected(bool revert);
    const HistoryRevision* selected() const;
    void showDiff();
    void revertSelected();
    void putLabel();

    LocalHistory* history_;
    QString filePath_;
    std::function<std::optional<QString>()> currentText_;
    std::function<void(const HistoryTexts&)> revert_;
    QListWidget* list_;
    QPushButton* diff_;
    QPushButton* revertButton_;
    QPushButton* label_;
    QList<HistoryRevision> revisions_;
    QDateTime initialRevision_;
};

}  // namespace je
