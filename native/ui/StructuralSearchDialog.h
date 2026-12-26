#pragma once

#include "core/LspTypes.h"
#include "core/OwnEdits.h"
#include "syntax/StructuralSearch.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QPointer>
#include <QSet>

#include <atomic>
#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace je {

class CodeEditor;
class FileIndex;
class ReplaceJob;

/// 對話框向主視窗要的東西 / What the dialog needs from the main window.
struct StructuralSearchHooks {
    std::function<CodeEditor*()> currentEditor;
    std::function<QList<CodeEditor*>()> editors;
    std::function<CodeEditor*(const QString&)> editorForPath;
    std::function<void(const QString& path, int line, int column)> openLocation;
    std::function<void(const QString& path, const QList<SavedText>& saves)> written;
};

/// 一個符合處；範圍是 LSP 的行與 UTF-16 欄，可以直接交給 ReplaceJob。
/// One match; the range is in LSP lines and UTF-16 columns, ready for ReplaceJob.
struct StructuralHit {
    LspRange range;
    QString text;
    QString replacement;
};

/// 工作執行緒要比對的一個檔案；snapshot 不是 -1 時 buffer 是編輯器的內容，否則從磁碟讀。
/// One file for the worker; with a snapshot, buffer holds the editor's text, otherwise the disk is read.
struct StructuralFileJob {
    QString path;
    QString buffer;
    int snapshot = -1;
    int start = 0;
    int end = -1;
};

/// 一個檔案的符合處；snapshot 指向搜尋時的編輯器快照，-1 表示讀自磁碟。
/// One file's matches; snapshot indexes the editor snapshot taken for the search, -1 for a disk file.
struct StructuralFileHits {
    QString path;
    int snapshot = -1;
    QList<StructuralHit> hits;
};

/// Edit › Find › Search Structurally… 與 Replace Structurally…（PyCharm 的結構化搜尋與取代）。
/// 專案範圍在工作執行緒上比對；取代時每個檔案是一個復原步驟。
/// Edit › Find › Search Structurally… and Replace Structurally… (PyCharm's Structural Search and Replace).
/// Project scope matches on a worker thread; replacing makes one undo step per file.
class StructuralSearchDialog final : public QDialog {
    Q_OBJECT

public:
    StructuralSearchDialog(FileIndex* index, StructuralSearchHooks hooks, QWidget* parent = nullptr);
    ~StructuralSearchDialog() override;

    /// 重用視窗已有的對話框，沒有才建立 / Reuse the window's dialog, creating it only once.
    static void showFor(QWidget* window, FileIndex* index, const StructuralSearchHooks& hooks, bool replace);
    void setReplaceMode(bool replace);

private:
    struct Snapshot {
        QPointer<CodeEditor> editor;
        int revision = -1;
    };

    void createTemplateRow(QVBoxLayout* layout);
    void createVariablesTable();
    void createControls(QVBoxLayout* layout);
    void wireActions();
    void loadTemplates();
    void populateTemplates();
    void applyTemplate(int comboIndex);
    void showTemplate(const StructuralTemplate& entry);
    void saveTemplate();
    void deleteTemplate();
    StructuralTemplate currentTemplate() const;
    QList<StructuralVariable> tableVariables() const;
    void setTableVariables(const QList<StructuralVariable>& variables);
    QWidget* countBox(const QString& name, int value, bool maximum);
    void refreshVariables();
    void refreshTargets(const QStringList& names);
    void startSearch();
    bool collectEditorJob(bool selection);
    bool collectProjectJobs();
    void onSearchFinished();
    void showResults();
    void openHit(const QTreeWidgetItem* item);
    void cancelSearch();
    void clearResults();
    void replaceHits(bool all);
    bool resultsAreCurrent() const;
    void replaceInEditor(const WorkspaceEdits& edits);
    void onReplaced(int files, const QStringList& skipped, bool cancelled);

    FileIndex* index_;
    StructuralSearchHooks hooks_;
    QComboBox* templates_ = nullptr;
    QPushButton* deleteTemplate_ = nullptr;
    QPlainTextEdit* search_ = nullptr;
    QLabel* replacementLabel_ = nullptr;
    QPlainTextEdit* replacement_ = nullptr;
    QTableWidget* variables_ = nullptr;
    QComboBox* target_ = nullptr;
    QComboBox* scope_ = nullptr;
    QPushButton* find_ = nullptr;
    QPushButton* replaceSelected_ = nullptr;
    QPushButton* replaceAll_ = nullptr;
    QLabel* status_ = nullptr;
    QTreeWidget* results_ = nullptr;
    QTimer* refresh_ = nullptr;

    QList<StructuralTemplate> templateList_;
    int builtinCount_ = 0;
    /// 使用者改過次數的變數不再套預設值 / Variables whose counts the user changed keep them.
    QSet<QString> editedCounts_;
    bool replaceMode_ = false;
    bool waitingForIndex_ = false;
    bool searchedReplacing_ = false;
    /// 搜尋當時的範圍；之後改下拉選單不影響要取代的結果 / The scope searched; changing the combo later keeps it.
    int searchedScope_ = 0;
    QList<Snapshot> snapshots_;
    QList<StructuralFileJob> jobs_;
    QList<StructuralFileHits> found_;
    bool truncated_ = false;
    QFutureWatcher<QList<StructuralFileHits>>* watcher_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancel_;
    ReplaceJob* replaceJob_ = nullptr;
};

}  // namespace je
