#pragma once

#include "ui/EditorOutline.h"

#include <QList>
#include <QPointer>
#include <QWidget>

class QTimer;
class QToolButton;
class QTreeView;

namespace je {

class CodeEditor;
class EditorLsp;
class StructureModel;

/// Structure 工具視窗：目前檔案的類別、函式與變數樹。只有看得見時才更新，編輯後延遲一下再問伺服器。
/// The Structure tool window: the current file's classes, functions and variables as a tree. It only
/// refreshes while visible, and asks the server a moment after editing stops.
class StructurePanel : public QWidget {
    Q_OBJECT

public:
    explicit StructurePanel(QWidget* parent = nullptr);

    void setEditor(CodeEditor* editor, EditorLsp* lsp);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void scheduleRefresh();
    void refresh();
    void activate(const QModelIndex& index);
    void followCaret(int line);

    QTreeView* tree_;
    StructureModel* model_;
    OutlineRequest request_;
    QToolButton* followButton_;
    QTimer* timer_;
    QPointer<CodeEditor> editor_;
    QPointer<EditorLsp> lsp_;
    QList<QMetaObject::Connection> connections_;
    bool dirty_ = true;
};

}  // namespace je
