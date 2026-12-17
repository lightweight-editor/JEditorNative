#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>

class QSplitter;
class QTabWidget;
class QWidget;

namespace je {

class CodeEditor;

/// PyCharm 的分割編輯器：主要分頁群組旁邊的第二個群組，放同一份文件的第二個檢視。
/// 文件、存檔、語言伺服器與工作階段仍屬於主要群組裡的編輯器；第二個群組只是另一個看的位置。
/// PyCharm's split editors: a second tab group beside the main one, holding second views of the same
/// documents. Documents, saving, language servers and the session still belong to the editors in the
/// main group; the second group is just another place to look from.
class EditorSplitGroups : public QObject {
    Q_OBJECT

public:
    /// 新檢視建立後由視窗補上語言伺服器、視覺輔助等 / The window adds the language server and visual aids to a new view.
    using ViewSetup = std::function<void(CodeEditor* view)>;

    EditorSplitGroups(QTabWidget* mainTabs, ViewSetup setup, QWidget* parent);

    /// 放主要群組與第二個群組的分割器，取代主要群組在版面裡的位置 / The splitter holding both groups.
    QSplitter* splitter() const { return splitter_; }

    /// 在第二個群組開 primary 的檢視（已開就切過去）/ Open a view of primary in the second group, or switch to it.
    CodeEditor* openView(CodeEditor* primary, Qt::Orientation orientation);
    /// 最後操作的是第二個群組時，它目前的檢視 / The second group's current view when it was used last.
    CodeEditor* activeView() const;
    bool isSplit() const;
    bool closeActiveView();
    void closeAllViews();
    QStringList viewPaths() const;
    Qt::Orientation orientation() const;

signals:
    /// 目前作用中的群組或它的分頁變了 / The active group or its current tab changed.
    void activeChanged();

private:
    void ensureGroup();
    void onFocusChanged(QWidget* now);
    void closeView(int index);
    void updateTitle(CodeEditor* view);

    QTabWidget* mainTabs_;
    ViewSetup setup_;
    QSplitter* splitter_;
    QTabWidget* group_ = nullptr;
    bool secondaryActive_ = false;
};

}  // namespace je
