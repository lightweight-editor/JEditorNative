#pragma once

#include "core/LspTypes.h"

#include <QList>
#include <QPointer>
#include <QWidget>

class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class CodeEditor;
class EditorLsp;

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

private:
    void scheduleRefresh();
    void refresh();
    void populate(const QList<SymbolEntry>& symbols);
    void followCaret(int line);

    QTreeWidget* tree_;
    QToolButton* followButton_;
    QTimer* timer_;
    QPointer<CodeEditor> editor_;
    QPointer<EditorLsp> lsp_;
    QList<SymbolEntry> symbols_;
    QList<QTreeWidgetItem*> items_;
    QList<QMetaObject::Connection> connections_;
    bool dirty_ = true;
};

}  // namespace je
