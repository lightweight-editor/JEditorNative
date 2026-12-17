#pragma once

#include "core/TextSearch.h"

#include <QWidget>

#include <functional>
#include <optional>

class QCheckBox;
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
    void setOpenFiles(std::function<QStringList()> openFiles) { openFiles_ = std::move(openFiles); }

signals:
    void locationActivated(const QString& path, int line, int column);

private:
    void startSearch();
    void onFinished(const QList<SearchHit>& hits, bool truncated);
    QStringList filesInScope() const;
    void replaceAll();
    bool replaceInFile(const QString& path, const QRegularExpression& pattern, int* count);

    FileIndex* index_;
    ProjectSearch* search_;
    QLineEdit* input_;
    QCheckBox* caseSensitive_;
    QCheckBox* wholeWord_;
    QCheckBox* regex_;
    QLabel* status_;
    QLineEdit* replace_;
    QToolButton* replaceAll_;
    QComboBox* scope_;
    QLineEdit* directory_;
    QLineEdit* mask_;
    LocationsPanel* results_;
    bool waitingForIndex_ = false;
    QStringList hitFiles_;
    std::optional<QRegularExpression> lastPattern_;
    QString lastQuery_;
    std::function<CodeEditor*(const QString&)> editorFor_;
    std::function<QStringList()> openFiles_;
};

}  // namespace je
