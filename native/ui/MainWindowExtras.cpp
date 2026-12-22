// MainWindow 補上 PyCharm 預設鍵盤配置裡剩下的小動作：分頁與專案視窗切換、結果清單的下一筆、
// 快速計算運算式、快速切換配色、專案結構、Tests 視窗與自訂區段。
// The last small actions of PyCharm's default keymap: tab and project-window switching, next result
// in a list, quick evaluate, quick switch scheme, project structure, the Tests window and custom regions.

#include "core/LspFeatures.h"
#include "ui/AppearanceMenu.h"
#include "ui/CodeEditor.h"
#include "ui/DebugSession.h"
#include "ui/ProjectStructurePage.h"
#include "ui/MainWindow.h"
#include "ui/QuickOpenDialog.h"
#include "ui/TestsPanel.h"
#include "ui/ToolWindows.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCursor>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QToolTip>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

QMenu* menuWithText(QMenuBar* bar, const QString& text) {
    for (QAction* action : bar->actions()) {
        if (action->menu() != nullptr && action->text() == text) {
            return action->menu();
        }
    }
    return nullptr;
}

// 在一個清單或樹裡往前或往後一筆並開啟它；樹會走進子節點，像 PyCharm 的 Next Occurrence
// Move one item forwards or backwards in a list or tree and open it; trees are walked into their
// children, like PyCharm's Next Occurrence.
void stepResult(QAbstractItemView* view, int direction) {
    QAbstractItemModel* model = view->model();
    if (model == nullptr || model->rowCount() == 0) {
        return;
    }
    QModelIndex index = view->currentIndex();
    const auto next = [model](QModelIndex at) {
        if (model->rowCount(at) > 0) {
            return model->index(0, 0, at);
        }
        while (at.isValid()) {
            const QModelIndex sibling = at.sibling(at.row() + 1, 0);
            if (sibling.isValid()) {
                return sibling;
            }
            at = at.parent();
        }
        return QModelIndex();
    };
    const auto previous = [model](QModelIndex at) {
        const QModelIndex sibling = at.sibling(at.row() - 1, 0);
        if (!sibling.isValid()) {
            return at.parent();
        }
        QModelIndex deepest = sibling;
        while (model->rowCount(deepest) > 0) {
            deepest = model->index(model->rowCount(deepest) - 1, 0, deepest);
        }
        return deepest;
    };
    QModelIndex target = !index.isValid() ? model->index(0, 0) : (direction > 0 ? next(index) : previous(index));
    // 只停在葉節點（真正的結果），群組標題略過 / Stop only at leaves, the real results, skipping group headers.
    while (target.isValid() && model->rowCount(target) > 0) {
        target = direction > 0 ? next(target) : previous(target);
    }
    if (target.isValid()) {
        view->setCurrentIndex(target);
        view->scrollTo(target);
        emit view->activated(target);
    }
}

}  // namespace

void MainWindow::addPyCharmExtras() {
    if (QMenu* navigate = menuWithText(menuBar(), tr("&Navigate"))) {
        navigate->addSeparator();
        addAction(navigate, tr("Next Editor Tab"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Right), [this] {
            tabs_->setCurrentIndex((tabs_->currentIndex() + 1) % std::max(1, tabs_->count()));
        });
        addAction(navigate, tr("Previous Editor Tab"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Left), [this] {
            tabs_->setCurrentIndex((tabs_->currentIndex() + tabs_->count() - 1) % std::max(1, tabs_->count()));
        });
        addAction(navigate, tr("Next Occurrence in Results"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Down),
                  [this] { stepBottomResult(1); });
        addAction(navigate, tr("Previous Occurrence in Results"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Up),
                  [this] { stepBottomResult(-1); });
        addAction(navigate, tr("Custom Folding Region…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Period),
                  [this] { goToCustomRegion(); });
    }
    addExtraWindowActions();
    if (QMenu* runMenu = menuWithText(menuBar(), tr("R&un"))) {
        addAction(runMenu, tr("Quick Evaluate Expression"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F8),
                  [this] { quickEvaluate(); });
    }
}

void MainWindow::addExtraWindowActions() {
    QMenu* view = menuWithText(menuBar(), tr("&View"));
    if (view == nullptr) {
        return;
    }
    addAction(view, tr("Quick Switch Scheme…"), QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft), [this] {
        QMenu menu(this);
        addAppearanceMenu(&menu, this);
        menu.exec(QCursor::pos());
    });
    toolWindows_->link(QStringLiteral("tests"), addAction(view, tr("Tests"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_8), [this] { showBottomPanel(tests_); }));
    addAction(view, tr("Project Structure…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_S),
              [this] { showSettings(ProjectStructurePage::tr("Project Structure")); });
    addAction(view, tr("Next Project Window"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_BracketRight),
              [this] { switchProjectWindow(1); });
    addAction(view, tr("Previous Project Window"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_BracketLeft),
              [this] { switchProjectWindow(-1); });
}

void MainWindow::stepBottomResult(int direction) {
    QWidget* panel = activeToolTab();
    if (!panel) {
        panel = toolWindows_->currentPanel();
    }
    auto* view = panel != nullptr ? panel->findChild<QAbstractItemView*>() : nullptr;
    if (view == nullptr) {
        statusBar()->showMessage(tr("No results to step through"), kStatusMessageMs);
        return;
    }
    stepResult(view, direction);
}

void MainWindow::switchProjectWindow(int direction) {
    // 同一個行程裡的專案視窗依建立順序輪流 / The project windows of this process take turns in creation order.
    QList<MainWindow*> windows;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (auto* window = qobject_cast<MainWindow*>(widget); window != nullptr && window->isVisible()) {
            windows.append(window);
        }
    }
    if (windows.size() < 2) {
        return;
    }
    const qsizetype index = windows.indexOf(this);
    MainWindow* target = windows[(index + direction + windows.size()) % windows.size()];
    target->raise();
    target->activateWindow();
}

void MainWindow::quickEvaluate() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || !debugSession_->isPaused()) {
        statusBar()->showMessage(tr("Quick Evaluate works while the program is paused"), kStatusMessageMs);
        return;
    }
    QString expression = editor->textCursor().selectedText().trimmed();
    if (expression.isEmpty()) {
        expression = editor->wordAt(editor->textCursor());
    }
    if (expression.isEmpty()) {
        return;
    }
    const QPoint where = editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft());
    debugSession_->evaluate(expression, editor, [editor, expression, where](bool ok, const QString& result) {
        QToolTip::showText(where, QStringLiteral("%1 = %2").arg(expression, ok ? result : tr("(error) %1").arg(result)), editor);
    });
}

void MainWindow::goToCustomRegion() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    const QList<NamedRegion> regions = customRegions(editor->currentText());
    if (regions.isEmpty()) {
        statusBar()->showMessage(tr("No custom folding regions (# region … # endregion) in this file"), kStatusMessageMs);
        return;
    }
    auto* dialog = new QuickOpenDialog(this, tr("Custom folding region"));
    QList<QuickItem> items;
    for (const NamedRegion& region : regions) {
        const QString name = region.name.isEmpty() ? tr("(unnamed)") : region.name;
        items.append({name, tr("line %1").arg(region.range.startLine + 1), region.range.startLine});
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    const QPointer<CodeEditor> target = editor;
    connect(dialog, &QuickOpenDialog::chosen, this, [this, target](const QVariant& value) {
        if (target != nullptr) {
            recordCurrentPlace();
            target->goTo({value.toInt(), 0});
        }
    });
    dialog->popup();
}

}  // namespace je
