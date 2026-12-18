#include "ui/MainWindow.h"

#include "ui/QuickOpenDialog.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDockWidget>
#include <QSet>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>

#include <utility>

namespace je {

namespace {

constexpr int kStatusMessageMs = 4000;

void movePage(QTabWidget* source, int from, QTabWidget* target, int to) {
    QWidget* page = source->widget(from);
    const QString title = source->tabText(from);
    const auto icon = source->tabIcon(from);
    const QString tip = source->tabToolTip(from);
    source->removeTab(from);
    const int index = target->insertTab(to, page, icon, title);
    target->setTabToolTip(index, tip);
    target->setCurrentIndex(index);
}

struct ToolCommand {
    QString label;
    QString keys;
    std::function<void()> run;
};

void appendButtons(QList<ToolCommand>& commands, QWidget* panel) {
    QSet<QString> seen;
    for (auto* button : panel->findChildren<QAbstractButton*>()) {
        if (!button->isVisibleTo(panel) || !button->isEnabled() || button->objectName().startsWith(QStringLiteral("qt_"))) {
            continue;
        }
        auto* tool = qobject_cast<QToolButton*>(button);
        if (tool && tool->menu()) {
            continue;
        }
        auto label = button->text().remove(u'&').trimmed();
        if (label.isEmpty()) {
            label = button->accessibleName();
        }
        if (label.isEmpty()) {
            label = button->toolTip().section(u'\n', 0, 0).trimmed();
        }
        if (label.isEmpty() || seen.contains(label) || label.contains(u'<')) {
            continue;
        }
        seen.insert(label);
        commands.append({label, button->shortcut().toString(QKeySequence::NativeText), [guard = QPointer<QAbstractButton>(button)] {
            if (guard && guard->isEnabled() && guard->isVisible()) {
                guard->click();
            }
        }});
    }
}

}  // namespace

QWidget* MainWindow::activeToolTab() const {
    auto* current = tabs_->currentWidget();
    QWidget* focus = QApplication::focusWidget();
    if (current && toolOrder_.contains(current) && bottomTabs_ != focus && !bottomTabs_->isAncestorOf(focus)) {
        return current;
    }
    return nullptr;
}

void MainWindow::toggleToolTab() {
    if (auto* panel = activeToolTab()) {
        dockToolTab(panel, true);
        return;
    }
    if (!bottomTabs_->currentWidget()) {
        statusBar()->showMessage(tr("Choose a tool window tab first."), kStatusMessageMs);
        return;
    }
    liftToolTab(bottomTabs_->currentWidget());
}

void MainWindow::liftToolTab(QWidget* page) {
    const int slot = bottomTabs_->indexOf(page);
    if (slot < 0) {
        return;
    }
    // 保存頁面順序，搬移原本的元件。終端機、偵錯工作與目前選取都保留。
    // Move the live widget and retain its ordering, terminal, debug sessions and selection.
    for (int i = 0; i < bottomTabs_->count(); ++i) {
        auto* panel = bottomTabs_->widget(i);
        if (!toolOrder_.contains(panel)) {
            toolOrder_.append(panel);
        }
    }
    movePage(bottomTabs_, slot, tabs_, tabs_->count());
    bottomDock_->hide();
    page->setFocus(Qt::ShortcutFocusReason);
}

void MainWindow::dockToolTab(QWidget* panel, bool reveal) {
    const int index = tabs_->indexOf(panel);
    if (!panel || index < 0 || !toolOrder_.contains(panel)) {
        return;
    }
    int position = 0;
    for (const auto& before : std::as_const(toolOrder_)) {
        if (before == panel) {
            break;
        }
        if (before && bottomTabs_->indexOf(before) >= 0) {
            ++position;
        }
    }
    movePage(tabs_, index, bottomTabs_, position);
    if (reveal) {
        showBottomPanel(panel);
        panel->setFocus(Qt::ShortcutFocusReason);
    }
}

void MainWindow::restoreToolTabs() {
    const auto order = toolOrder_;
    for (const auto& panel : order) {
        dockToolTab(panel, false);
    }
    toolOrder_.clear();
}

void MainWindow::showQuickToolActions() {
    QWidget* lifted = activeToolTab();
    QPointer<QWidget> panel = lifted ? lifted : bottomTabs_->currentWidget();
    if (!panel) {
        statusBar()->showMessage(tr("Choose a tool window tab first."), kStatusMessageMs);
        return;
    }
    QList<ToolCommand> commands;
    if (lifted) {
        commands.append({tr("Return to Tool Window"), QStringLiteral("Alt+Shift+Enter"), [this, panel] { dockToolTab(panel, true); }});
        commands.append({tr("Restore Default Layout"), QStringLiteral("Shift+F12"), [this] {
            restoreToolTabs();
            layoutBeforeMaximize_.clear();
            restoreState(defaultLayout_);
        }});
    } else {
        commands.append({tr("Open as Editor Tab"), QStringLiteral("Alt+Shift+Enter"), [this, panel] { liftToolTab(panel); }});
        commands.append({tr("Maximize Tool Window"), QStringLiteral("Ctrl+Shift+'"), [this] { toggleMaximizeToolWindow(); }});
        commands.append({tr("Hide Tool Window"), {}, [this] { bottomDock_->hide(); }});
    }
    appendButtons(commands, panel);
    QList<QuickItem> items;
    for (int i = 0; i < commands.size(); ++i) {
        items.append({commands.at(i).label, commands.at(i).keys, i});
    }
    auto* chooser = new QuickOpenDialog(this, tr("Quick Actions…"));
    chooser->setKeepOrder(true);
    chooser->setItems(std::move(items));
    connect(chooser, &QuickOpenDialog::chosen, this, [this, panel, commands, lifted](const QVariant& result) {
        const int row = result.toInt();
        QWidget* active = lifted ? tabs_->currentWidget() : bottomTabs_->currentWidget();
        if (panel && active == panel && row >= 0 && row < commands.size()) {
            commands.at(row).run();
        }
    });
    chooser->popup();
}

}  // namespace je
