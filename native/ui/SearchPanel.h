#pragma once

#include "core/TextSearch.h"
#include "ui/ReplaceJob.h"

#include <QWidget>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QToolButton;

namespace je {

class CodeEditor;
class FileIndex;
class LocationsPanel;

/// 在整個專案中尋找文字（Ctrl+Shift+F），在背景執行緒搜尋。
/// Find in files (Ctrl+Shift+F), searched on a worker thread.
class SearchPanel : public QWidget {
    Q_OBJECT

public:
    SearchPanel(FileIndex* index, QWidget* parent = nullptr);

    /// 帶入要找的文字並把焦點放到輸入框 / Fill in the text to find and focus the input.
    void focusSearch(const QString& text);
    /// Replace in Files（Ctrl+Shift+R）：顯示取代欄 / Replace in Files (Ctrl+Shift+R): show the replace field.
    void focusReplace(const QString& text);
    /// 開著的檔案要透過編輯器改（保留復原），其餘直接寫檔 / Open files change through their editor (keeping undo).
    void setEditorLookup(std::function<CodeEditor*(const QString&)> lookup) { editorFor_ = std::move(lookup); }
    void openingFile(const QString& path);
    void checkOpenFiles();
    void setOpenFiles(std::function<QStringList()> openFiles) { openFiles_ = std::move(openFiles); }

signals:
    void locationActivated(const QString& path, int line, int column);
    void written(const QString& path, const QList<je::SavedText>& saves);

private:
    void wireActions();
    void resetSearch();
    void startSearch();
    void onFinished(const QList<SearchHit>& hits, bool truncated);
    QStringList filesInScope(SearchScope& scope);
    void replaceAll();
    void runReplacement();
    void onReplaced(int count, const QStringList& skipped, bool cancelled);

    FileIndex* index_;
    ProjectSearch* search_;
    QLineEdit* input_;
    QToolButton* caseSensitive_;
    QToolButton* wholeWord_;
    QToolButton* regex_;
    QLabel* status_;
    QLineEdit* replace_;
    QToolButton* replaceAll_;
    QComboBox* scope_;
    QLineEdit* directory_;
    QLineEdit* mask_;
    LocationsPanel* results_;
    bool waitingForIndex_ = false;
    quint64 request_ = 0;
    QString completion_;
    ReplaceJob* job_ = nullptr;
    QHash<QString, ReplaceTarget> snapshots_;
    QList<ReplaceTarget> targets_;
    int externalTargets_ = 0;
    std::optional<QRegularExpression> lastPattern_;
    QString lastQuery_;
    std::function<CodeEditor*(const QString&)> editorFor_;
    std::function<QStringList()> openFiles_;
};

}  // namespace je
