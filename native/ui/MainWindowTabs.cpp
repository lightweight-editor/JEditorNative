// MainWindow 的釘選分頁、重新開啟關閉的分頁與和剪貼簿比較，照 PyCharm 的 Editor Tabs 動作。
// Pinned tabs, reopening closed tabs and comparing with the clipboard in MainWindow, after PyCharm's
// Editor Tabs actions.

#include "ui/MainWindow.h"

#include "ui/CodeEditor.h"
#include "ui/DiffView.h"
#include "ui/EditingTools.h"
#include "ui/EditorSplit.h"
#include "ui/MarkdownPane.h"
#include "ui/Theme.h"

#include <QAction>
#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QTimer>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
// 釘選記在編輯器上：分頁移動或關掉都不必另外同步 / The pin lives on the editor, so moving or closing a tab
// needs no bookkeeping.
constexpr char kPinnedProperty[] = "jeditorPinnedTab";
// 編輯器右鍵選單收進這個屬性為 true 的視窗動作 / The editor's context menu picks up window actions with this
// property set.
constexpr char kEditorMenuProperty[] = "editorContextMenu";

// 圖釘以 16×16 的設計格畫，再依圖示大小縮放 / The pin is drawn on a 16×16 design grid, then scaled to the icon.
constexpr qreal kPinGrid = 16.0;
constexpr qreal kPinTilt = 45.0;
constexpr qreal kNeedleWidth = 1.5;
constexpr QPointF kPinCentre{8.0, 8.0};
constexpr QPointF kNeedleTop{8.0, 10.0};
constexpr QPointF kNeedleTip{8.0, 15.0};
constexpr QRectF kPinCap{4.0, 1.0, 8.0, 2.0};
constexpr QRectF kPinBody{5.5, 3.0, 5.0, 5.0};
constexpr QRectF kPinFlange{3.0, 8.0, 10.0, 2.0};

// 用調色盤的文字色畫向量圖釘，深淺主題都看得清楚，也不依賴表情符號字型
// A vector pin in the palette's text colour: legible in light and dark themes, with no emoji font needed.
QIcon pinIcon(const QWidget* widget) {
    const int side = widget->style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, widget);
    const qreal ratio = widget->devicePixelRatioF();
    QPixmap pixmap(QSize(side, side) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(side / kPinGrid, side / kPinGrid);
    painter.translate(kPinCentre);
    painter.rotate(kPinTilt);
    painter.translate(-kPinCentre);
    const QColor color = widget->palette().color(QPalette::WindowText);
    painter.setPen(QPen(color, kNeedleWidth, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(kNeedleTop, kNeedleTip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    for (const QRectF& part : {kPinCap, kPinBody, kPinFlange}) {
        painter.drawRect(part);
    }
    painter.end();
    return QIcon(pixmap);
}

// 分割群組裡的檢視沒有自己的分頁，釘選跟著主要群組的編輯器
// A view in the split group has no tab of its own; the pin belongs to the main group's editor.
const CodeEditor* tabEditor(const CodeEditor* editor) {
    return editor != nullptr && editor->isSecondaryView() ? editor->primaryEditor() : editor;
}

}  // namespace

bool MainWindow::isPinned(const CodeEditor* editor) {
    const CodeEditor* owner = tabEditor(editor);
    return owner != nullptr && owner->property(kPinnedProperty).toBool();
}

QList<CodeEditor*> MainWindow::unpinnedEditors(const QList<CodeEditor*>& list) {
    QList<CodeEditor*> result;
    for (CodeEditor* editor : list) {
        if (!isPinned(editor)) {
            result.append(editor);
        }
    }
    return result;
}

void MainWindow::setPinned(CodeEditor* editor, bool pinned) {
    auto* owner = const_cast<CodeEditor*>(tabEditor(editor));
    const int index = owner != nullptr ? tabs_->indexOf(MarkdownPane::pageFor(owner)) : -1;
    if (index < 0) {
        return;
    }
    owner->setProperty(kPinnedProperty, pinned);
    // 像 PyCharm：釘選的分頁排在最左邊，取消釘選的排在釘選的分頁後面
    // As in PyCharm: pinned tabs sit leftmost, and an unpinned tab goes right after the pinned ones.
    int target = 0;
    for (CodeEditor* other : editors()) {
        if (other != owner && isPinned(other)) {
            ++target;
        }
    }
    tabs_->tabBar()->moveTab(index, target);
    refreshPinIcons();
}

void MainWindow::refreshPinIcons() {
    const QIcon icon = pinIcon(tabs_->tabBar());
    for (int index = 0; index < tabs_->count(); ++index) {
        if (CodeEditor* editor = MarkdownPane::editorIn(tabs_->widget(index))) {
            tabs_->setTabIcon(index, isPinned(editor) ? icon : QIcon());
        }
    }
}

QStringList MainWindow::pinnedTabPaths() const {
    QStringList paths;
    for (CodeEditor* editor : editors()) {
        if (isPinned(editor) && !editor->filePath().isEmpty()) {
            paths.append(editor->filePath());
        }
    }
    return paths;
}

void MainWindow::rememberClosedTab(CodeEditor* editor) {
    if (!editor->filePath().isEmpty()) {
        closedTabs_.push({editor->filePath(), EditingTools::editorState(editor)});
    }
}

void MainWindow::reopenClosedTab() {
    // 已被刪掉或已經開著的檔案略過，往下找上一個 / Files deleted since, or open again, are skipped for the one before.
    const std::optional<ClosedTab> tab = closedTabs_.pop([this](const QString& path) {
        return QFileInfo(path).isFile() && editorForPath(path) == nullptr;
    });
    if (!tab) {
        statusBar()->showMessage(tr("No closed tab to reopen"), kStatusMessageMs);
        return;
    }
    recordCurrentPlace();
    if (CodeEditor* editor = openFile(tab->path)) {
        EditingTools::restoreEditorState(editor, tab->state);
    }
}

void MainWindow::compareWithClipboard(CodeEditor* editor) {
    if (editor == nullptr) {
        return;
    }
    QString clipboard = QGuiApplication::clipboard()->text();
    if (clipboard.isEmpty()) {
        statusBar()->showMessage(tr("The clipboard holds no text"), kStatusMessageMs);
        return;
    }
    clipboard.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    // 有選取就比較選取的文字，否則比較整個檔案，像 PyCharm；selectedText 以 U+2029 分段，要換回換行
    // The selection when there is one, else the whole file, as in PyCharm; selectedText separates lines with
    // U+2029, which must become line breaks again.
    const QTextCursor cursor = editor->textCursor();
    const bool selection = cursor.hasSelection();
    QString text = selection ? cursor.selectedText() : editor->currentText();
    text.replace(QChar::ParagraphSeparator, u'\n').replace(QChar::LineSeparator, u'\n');
    const QString name = editor->displayName();
    showSideBySideDiff(this, tr("Clipboard vs %1").arg(name), tr("Clipboard"), clipboard,
                       selection ? tr("Selection in %1").arg(name) : name, text);
}

void MainWindow::addTabCloseActions(QMenu& menu, CodeEditor* editor) {
    // 釘選的分頁不會被「關閉其他」「關閉右側」「關閉未修改」關掉，像 PyCharm；「全部關閉」才會
    // Pinned tabs survive Close Other Tabs, Close Tabs to the Right and Close Unmodified Tabs, as in PyCharm;
    // only Close All Tabs closes them.
    const QList<CodeEditor*> all = editors();
    const QList<CodeEditor*> unpinned = unpinnedEditors(all);
    QList<CodeEditor*> others = unpinned;
    others.removeAll(editor);
    const QList<CodeEditor*> right = unpinnedEditors(all.mid(all.indexOf(editor) + 1));
    QList<CodeEditor*> unmodified;
    for (CodeEditor* candidate : unpinned) {
        if (!candidate->document()->isModified()) {
            unmodified.append(candidate);
        }
    }
    const auto closing = [this](const QList<CodeEditor*>& list) { return [this, list] { requestCloseTabs(list); }; };
    menu.addAction(tr("Close"), this, [this, editor] { closeTab(tabs_->indexOf(MarkdownPane::pageFor(editor))); });
    menu.addAction(tr("Close Other Tabs"), this, closing(others));
    menu.addAction(tr("Close All Tabs"), this, closing(all));
    menu.addAction(tr("Close All but Pinned"), this, closing(unpinned));
    menu.addAction(tr("Close Tabs to the Right"), this, closing(right));
    menu.addAction(tr("Close Unmodified Tabs"), this, closing(unmodified));
}

void MainWindow::addTabPinActions(QMenu& menu, CodeEditor* editor) {
    const bool pinned = isPinned(editor);
    menu.addAction(pinned ? tr("Unpin Tab") : tr("Pin Tab"), this, [this, editor, pinned] { setPinned(editor, !pinned); });
    menu.addAction(tr("Reopen Closed Tab"), this, [this] { reopenClosedTab(); })->setEnabled(!closedTabs_.isEmpty());
    menu.addAction(tr("Compare with Clipboard"), this, [this, editor] { compareWithClipboard(editor); });
}

void MainWindow::addEditorTabActions(QMenu* view) {
    // PyCharm 的 Pin Active Tab 是勾選動作：勾選狀態跟著目前的分頁
    // PyCharm's Pin Active Tab is a toggle whose check mark follows the current tab.
    QAction* pin = view->addAction(tr("Pin Active Tab"));
    pin->setCheckable(true);
    const auto syncPin = [this, pin] { pin->setChecked(isPinned(currentEditor())); };
    connect(pin, &QAction::triggered, this, [this, syncPin] {
        CodeEditor* editor = currentEditor();
        setPinned(editor, !isPinned(editor));
        syncPin();
    });
    connect(tabs_, &QTabWidget::currentChanged, pin, syncPin);
    connect(split_, &EditorSplitGroups::activeChanged, pin, syncPin);
    addAction(view, tr("Close Other Tabs"), QKeySequence(), [this] {
        if (CodeEditor* editor = const_cast<CodeEditor*>(tabEditor(currentEditor()))) {
            QList<CodeEditor*> others = unpinnedEditors(editors());
            others.removeAll(editor);
            requestCloseTabs(others);
        }
    });
    addAction(view, tr("Close All but Pinned"), QKeySequence(), [this] { requestCloseTabs(unpinnedEditors(editors())); });
    // PyCharm 在 Windows 沒給 Reopen Closed Tab 快捷鍵（Ctrl+Shift+T 是 Go to Test）；可在鍵盤配置指定
    // PyCharm's Windows keymap leaves Reopen Closed Tab unbound (Ctrl+Shift+T is Go to Test); the Keymap page can
    // bind it.
    addAction(view, tr("Reopen Closed Tab"), QKeySequence(), [this] { reopenClosedTab(); });
    QAction* compare = addAction(view, tr("Compare with Clipboard"), QKeySequence(), [this] {
        compareWithClipboard(currentEditor());
    });
    compare->setProperty(kEditorMenuProperty, true);
    // 換主題時圖釘要換成新的文字色；等調色盤套用完再畫 / A theme change redraws the pins in the new text colour,
    // once the palette has been applied.
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] {
        QTimer::singleShot(0, this, [this] { refreshPinIcons(); });
    });
}

}  // namespace je
