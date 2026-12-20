#pragma once

#include "core/LocalHistory.h"

#include <QDialog>

#include <functional>

class QLabel;
class QPushButton;
class QSplitter;
class QTreeWidget;

namespace je {

class DiffView;

/// PyCharm 的 Recent Changes（Alt+Shift+C）：整個專案最近的 Local History 變更，依日期分組、新的在前，
/// 右邊預覽差異，可還原或開啟該檔案在那個版本的 Local History。
/// PyCharm's Recent Changes (Alt+Shift+C): the project's latest Local History changes grouped by day,
/// newest first, with a diff preview, Revert, and the file's Local History at that revision.
class RecentChangesDialog : public QDialog {
    Q_OBJECT

public:
    struct Hooks {
        /// 開啟某檔案的 Local History 並選取這個版本 / Open a file's Local History at this revision.
        std::function<void(const QString& path, const QDateTime& revision)> showHistory;
        /// 經由編輯器把檔案換成 text，可以復原 / Replace a file's text through its editor, undoably.
        std::function<void(const QString& path, const QString& text)> restore;
    };

    RecentChangesDialog(LocalHistory* history, const QString& projectRoot, Hooks hooks, QWidget* parent = nullptr);

private:
    void populate(const QList<HistoryChangeSet>& sets);
    QString title(const HistoryChangeSet& set) const;
    const HistoryChangeSet* currentSet() const;
    QList<HistoryEvent> currentEvents() const;
    void preview();
    void showPreview(const HistoryChangeTexts& texts, const QDateTime& time);
    void openSelected();
    void revertSelected();
    void setBusy(bool busy);

    LocalHistory* history_;
    QString root_;
    Hooks hooks_;
    QTreeWidget* tree_;
    QSplitter* splitter_;
    QLabel* placeholder_;
    DiffView* diff_ = nullptr;
    QPushButton* open_;
    QPushButton* revert_;
    QList<HistoryChangeSet> sets_;
    int previewRevision_ = 0;
    bool busy_ = false;
};

}  // namespace je
