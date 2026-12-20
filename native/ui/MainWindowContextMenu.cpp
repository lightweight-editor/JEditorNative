// MainWindow 的編輯器右鍵選單：照 PyCharm 的順序把常用的程式碼動作接在剪下複製貼上之後，長的部分用子選單；
// 一律重用主選單裡的同一個動作，快捷鍵、啟用狀態與外掛改的鍵盤配置都一致。
// The MainWindow part of the editor context menu: PyCharm's everyday code actions follow cut, copy and paste in
// PyCharm's order, with submenus for the long parts; the main menu's own actions are reused, so shortcuts, enabled
// states and keymap changes stay the same.

#include "ui/MainWindow.h"

#include "ui/MenuLayout.h"

#include <QMenu>
#include <QCoreApplication>
#include <QMenuBar>

namespace je {

namespace {

void addFound(QMenu* menu, QMenuBar* bar, std::initializer_list<const char*> sources) {
    for (const char* source : sources) {
        if (QAction* action = findMenuAction(bar, source)) {
            menu->addAction(action);
        }
    }
}

// 子選單裡只放找得到的動作；全都找不到就不加 / A submenu holds only the actions found, and is skipped when none is.
void addSubmenu(QMenu* menu, QMenuBar* bar, const char* title, std::initializer_list<const char*> sources) {
    auto* submenu = new QMenu(QCoreApplication::translate("MainWindow", title), menu);
    addFound(submenu, bar, sources);
    if (submenu->isEmpty()) {
        delete submenu;
        return;
    }
    menu->addMenu(submenu);
}

// 已有的子選單（Refactor、Folding…）直接整個接上 / An existing submenu (Refactor, Folding…) is attached as a whole.
void addExistingMenu(QMenu* menu, QMenuBar* bar, const char* source) {
    if (QAction* action = findMenuAction(bar, source); action != nullptr && action->menu() != nullptr) {
        menu->addAction(action->menu()->menuAction());
    }
}

}  // namespace

void MainWindow::extendEditorContextMenu(QMenu* menu, CodeEditor* editor) {
    if (editor == nullptr) {
        return;
    }
    QMenuBar* bar = menuBar();
    const QList<QAction*> standard = menu->actions();
    QAction* first = standard.isEmpty() ? nullptr : standard.first();
    // PyCharm 把 Show Context Actions 放在最上面 / PyCharm puts Show Context Actions at the top.
    if (QAction* intentions = findMenuAction(bar, QT_TR_NOOP("Show Intention Actions"))) {
        menu->insertAction(first, intentions);
        menu->insertSeparator(first);
    }
    addSubmenu(menu, bar, QT_TR_NOOP("Copy / Paste Special"),
               {QT_TR_NOOP("Copy Path/Reference…"), QT_TR_NOOP("Copy Absolute Path"), QT_TR_NOOP("Paste from History…"),
                QT_TR_NOOP("Paste as Plain Text")});
    menu->addSeparator();
    addFound(menu, bar, {QT_TR_NOOP("Find Usages")});
    addExistingMenu(menu, bar, QT_TR_NOOP("Go To"));
    addExistingMenu(menu, bar, QT_TR_NOOP("&Refactor"));
    addExistingMenu(menu, bar, QT_TR_NOOP("Folding"));
    addFound(menu, bar, {QT_TR_NOOP("Generate…")});
    menu->addSeparator();
    addFound(menu, bar, {QT_TR_NOOP("Run Current File"), QT_TR_NOOP("Debug Current File")});
    menu->addSeparator();
    addFound(menu, bar, {QT_TR_NOOP("Compare with Clipboard")});
    addSubmenu(menu, bar, QT_TR_NOOP("Git"),
               {QT_TR_NOOP("Annotate with Git Blame"), QT_TR_NOOP("Show Diff"), QT_TR_NOOP("Show History for Current File"),
                QT_TR_NOOP("Rollback Lines at Caret"), QT_TR_NOOP("Show Local History…")});
}

}  // namespace je
