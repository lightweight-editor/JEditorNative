#include "ui/MenuLayout.h"

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QMenuBar>

#include <utility>

namespace je {

namespace {

// 選單原文的翻譯；翻譯表以原文為鍵，與類別無關 / A menu text's translation; tables are keyed by source, not class.
QString translated(const char* source) {
    return QCoreApplication::translate("MainWindow", source);
}

QMenu* topMenu(QMenuBar* bar, const QString& title) {
    for (QAction* action : bar->actions()) {
        if (action->menu() != nullptr && menuItemText(action->text()) == title) {
            return action->menu();
        }
    }
    return nullptr;
}

QAction* findItem(QMenu* menu, const QString& title) {
    for (QAction* action : menu->actions()) {
        if (!action->isSeparator() && menuItemText(action->text()) == title) {
            return action;
        }
    }
    return nullptr;
}

QMenu* submenuFor(QMenu* menu, const QString& title, QAction* before) {
    if (QAction* existing = findItem(menu, title); existing != nullptr && existing->menu() != nullptr) {
        return existing->menu();
    }
    auto* submenu = new QMenu(title, menu);
    menu->insertMenu(before, submenu);
    return submenu;
}

void applyGroup(QMenuBar* bar, const MenuGroup& group) {
    QMenu* menu = topMenu(bar, menuItemText(translated(group.menu)));
    if (menu == nullptr) {
        return;
    }
    // 先在目標選單找，找不到再到其他頂層選單找：例如註解與即時範本照 PyCharm 歸到 Code
    // Look in the target menu first, then in the other top-level menus: comments and live templates, for example,
    // belong under Code as in PyCharm.
    QList<std::pair<QMenu*, QAction*>> moving;
    for (const char* item : group.items) {
        const QString title = menuItemText(translated(item));
        QMenu* owner = menu;
        QAction* action = findItem(menu, title);
        for (QAction* top : bar->actions()) {
            if (action != nullptr) {
                break;
            }
            if (top->menu() != nullptr && top->menu() != menu) {
                owner = top->menu();
                action = findItem(owner, title);
            }
        }
        if (action != nullptr) {
            moving.append({owner, action});
        }
    }
    if (moving.isEmpty()) {
        return;
    }
    // 子選單放在目標選單裡第一個被搬的項目原本的位置；全部來自別的選單時放在最後
    // The submenu takes the place of the first moved item that was in the target menu, or goes last when all
    // items come from other menus.
    QAction* anchor = nullptr;
    for (const auto& [owner, action] : moving) {
        if (owner == menu) {
            anchor = action;
            break;
        }
    }
    QMenu* submenu = submenuFor(menu, menuItemText(translated(group.submenu)), anchor);
    for (const auto& [owner, action] : moving) {
        owner->removeAction(action);
        submenu->addAction(action);
    }
}

}  // namespace

QString menuItemText(const QString& text) {
    QString plain = text.section(u'\t', 0, 0);
    plain.remove(u'&');
    return plain.trimmed();
}

namespace {

QAction* findIn(const QList<QAction*>& actions, const QString& title) {
    for (QAction* action : actions) {
        if (!action->isSeparator() && menuItemText(action->text()) == title) {
            return action;
        }
    }
    for (QAction* action : actions) {
        if (action->menu() != nullptr) {
            if (QAction* found = findIn(action->menu()->actions(), title)) {
                return found;
            }
        }
    }
    return nullptr;
}

}  // namespace

QAction* findMenuAction(QMenuBar* bar, const char* source) {
    return findIn(bar->actions(), menuItemText(translated(source)));
}

void tidySeparators(QMenu* menu) {
    bool previousWasSeparator = true;
    for (QAction* action : menu->actions()) {
        if (!action->isVisible()) {
            continue;
        }
        if (action->isSeparator()) {
            action->setVisible(!previousWasSeparator);
            previousWasSeparator = true;
            continue;
        }
        previousWasSeparator = false;
        if (action->menu() != nullptr) {
            tidySeparators(action->menu());
        }
    }
    const QList<QAction*> actions = menu->actions();
    for (auto it = actions.crbegin(); it != actions.crend() && ((*it)->isSeparator() || !(*it)->isVisible()); ++it) {
        (*it)->setVisible(false);
    }
}

void groupMenuItems(QMenuBar* bar, const QList<MenuGroup>& groups) {
    for (const MenuGroup& group : groups) {
        applyGroup(bar, group);
    }
    for (QAction* action : bar->actions()) {
        if (action->menu() != nullptr) {
            tidySeparators(action->menu());
        }
    }
}

}  // namespace je
