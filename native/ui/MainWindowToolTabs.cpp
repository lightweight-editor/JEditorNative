#include "ui/MainWindow.h"

#include "ui/CodeEditor.h"
#include "ui/DebugSession.h"
#include "ui/ProblemsPanel.h"
#include "ui/QuickOpenDialog.h"
#include "ui/RunPanel.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDockWidget>
#include <QMenu>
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

void MainWindow::registerToolDocks() {
    struct Entry {
        const char* id;
        const char* dock;
    };
    static constexpr Entry kDocks[] = {{"project", "ProjectDock"}, {"commit", "CommitDock"}, {"structure", "StructureDock"},
                                       {"bookmarks", "BookmarksDock"}, {"plots", "PlotsDock"}};
    for (const Entry& entry : kDocks) {
        if (auto* dock = findChild<QDockWidget*>(QLatin1StringView(entry.dock), Qt::FindDirectChildrenOnly)) {
            toolWindows_->addDock(QLatin1StringView(entry.id), dock);
            // 同一側的疊在一起，一次只顯示一個 / Those of one side are stacked, and one shows at a time.
            QDockWidget* front = dockWidgetArea(dock) == Qt::RightDockWidgetArea ? toolWindows_->dock(ToolSide::Right) : projectDock_;
            if (dock != front) {
                tabifyDockWidget(front, dock);
                dock->hide();
            }
        }
    }
    connect(toolWindows_, &ToolWindows::optionsRequested, this, [this](QMenu* menu, QWidget* panel) {
        menu->addAction(tr("Open as Editor Tab"), this, [this, panel] { liftToolTab(panel); });
        menu->addAction(tr("Maximize Tool Window"), this, [this] { toggleMaximizeToolWindow(); });
        menu->addAction(tr("Quick Actions…"), this, [this] { showQuickToolActions(); });
    });
    // 執行中與有錯誤時在圖示上點一個小圓點 / A dot on the icon marks a running program or errors.
    connect(run_, &RunPanel::runningChanged, this, [this](bool running) {
        toolWindows_->setBadge(QStringLiteral("run"), running ? std::optional(IconTone::Success) : std::nullopt);
    });
    connect(debugSession_, &DebugSession::stateChanged, this, [this] {
        toolWindows_->setBadge(QStringLiteral("debug"), debugSession_->isActive() ? std::optional(IconTone::Success) : std::nullopt);
    });
    connect(problems_, &ProblemsPanel::countsChanged, this, [this](int errors, int) {
        toolWindows_->setBadge(QStringLiteral("problems"), errors > 0 ? std::optional(IconTone::Error) : std::nullopt);
    });
}

void MainWindow::hideToolPanel() {
    toolWindows_->hideActive();
    if (CodeEditor* editor = currentEditor()) {
        editor->setFocus();
    }
}

QWidget* MainWindow::activeToolTab() const {
    auto* current = tabs_->currentWidget();
    QWidget* focus = QApplication::focusWidget();
    // 焦點在工具視窗裡時，動作對那個工具視窗生效 / With the focus inside a tool window, actions apply to that one.
    for (const QWidget* widget = focus; widget != nullptr; widget = widget->parentWidget()) {
        if (qobject_cast<const QDockWidget*>(widget) != nullptr) {
            return nullptr;
        }
    }
    return current != nullptr && toolWindows_->owns(current) ? current : nullptr;
}

void MainWindow::toggleToolTab() {
    if (auto* panel = activeToolTab()) {
        dockToolTab(panel, true);
        return;
    }
    QWidget* panel = toolWindows_->currentPanel();
    if (panel == nullptr) {
        statusBar()->showMessage(tr("Choose a tool window tab first."), kStatusMessageMs);
        return;
    }
    liftToolTab(panel);
}

void MainWindow::liftToolTab(QWidget* page) {
    QTabWidget* home = toolWindows_->homeOf(page);
    if (home == nullptr) {
        return;
    }
    // 搬移原本的元件，終端機、偵錯工作與目前選取都保留 / Move the live widget, keeping its terminal, debug sessions and selection.
    toolWindows_->conceal(page);
    movePage(home, home->indexOf(page), tabs_, tabs_->count());
    page->setFocus(Qt::ShortcutFocusReason);
}

void MainWindow::dockToolTab(QWidget* panel, bool reveal) {
    const int index = tabs_->indexOf(panel);
    if (!panel || index < 0 || !toolWindows_->owns(panel)) {
        return;
    }
    tabs_->removeTab(index);
    toolWindows_->takeBack(panel);
    if (reveal) {
        showBottomPanel(panel);
        panel->setFocus(Qt::ShortcutFocusReason);
    }
}

void MainWindow::restoreToolTabs() {
    for (int index = tabs_->count() - 1; index >= 0; --index) {
        dockToolTab(tabs_->widget(index), false);
    }
}

void MainWindow::showQuickToolActions() {
    QWidget* lifted = activeToolTab();
    QPointer<QWidget> panel = lifted ? lifted : toolWindows_->currentPanel();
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
        commands.append({tr("Hide Tool Window"), {}, [this, panel] { toolWindows_->conceal(panel); }});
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
        QWidget* active = lifted ? tabs_->currentWidget() : toolWindows_->currentPanel();
        if (panel && active == panel && row >= 0 && row < commands.size()) {
            commands.at(row).run();
        }
    });
    chooser->popup();
}

}  // namespace je
