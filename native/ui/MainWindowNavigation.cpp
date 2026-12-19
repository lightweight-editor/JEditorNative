// MainWindow 的瀏覽歷程、複製路徑、剪貼簿歷程、分頁管理與磁碟同步。
// The navigation history, copy path, clipboard history, tab management and disk sync of MainWindow.

#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "core/PathReference.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/MarkdownPane.h"
#include "ui/ProjectView.h"
#include "ui/QuickOpenDialog.h"
#include "ui/SettingsDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kClipboardHistoryLimit = 30;
constexpr qsizetype kClipboardEntryLimit = 512 * 1024;
constexpr int kClipboardPreviewLength = 120;
constexpr int kMenuPreviewLength = 70;

// 剪貼簿歷程由所有視窗共用，只接一次訊號 / The clipboard history is shared by every window and connected once.
QStringList& clipboardHistory() {
    static QStringList history;
    static bool connected = false;
    if (!connected) {
        connected = true;
        QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, qApp, [] {
            const QString text = QGuiApplication::clipboard()->text();
            if (text.trimmed().isEmpty() || text.size() > kClipboardEntryLimit) {
                return;
            }
            history = pushRecent(history, text, kClipboardHistoryLimit);
        });
    }
    return history;
}

QString elide(QString text, int length) {
    text.replace(u'\n', QStringLiteral(" ⏎ "));
    return text.size() > length ? text.left(length) + QStringLiteral("…") : text;
}

}  // namespace

void MainWindow::watchClipboard() {
    clipboardHistory();
}

NavigationPoint MainWindow::currentPlace() const {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->filePath().isEmpty()) {
        return {};
    }
    const auto position = editor->lspPosition(editor->textCursor().position());
    return {editor->filePath(), position.line, position.character};
}

void MainWindow::recordCurrentPlace() {
    if (!navigating_) {
        history_.record(currentPlace());
    }
}

void MainWindow::goToPlace(const NavigationPoint& point) {
    navigating_ = true;
    if (CodeEditor* editor = openFile(point.path)) {
        editor->goTo({point.line, point.column});
    }
    navigating_ = false;
    lastPlace_ = currentPlace();
}

void MainWindow::navigateBack() {
    if (const std::optional<NavigationPoint> point = history_.back(currentPlace())) {
        goToPlace(*point);
    }
}

void MainWindow::navigateForward() {
    if (const std::optional<NavigationPoint> point = history_.forward(currentPlace())) {
        goToPlace(*point);
    }
}

void MainWindow::copyToClipboard(const QString& text) {
    QGuiApplication::clipboard()->setText(text);
    statusBar()->showMessage(tr("Copied: %1").arg(elide(text, kClipboardPreviewLength)), kStatusMessageMs);
}

void MainWindow::copyPathPopup(const QString& path) {
    if (path.isEmpty()) {
        return;
    }
    // 每一項直接顯示要複製的內容，和 PyCharm 的 Copy Path/Reference 選單一樣
    // Each entry shows what it will copy, like PyCharm's Copy Path/Reference popup.
    const QString absolute = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    const QString relative = pathFromRoot(fileIndex_->layout().contentRootFor(path), path);
    const QString name = QFileInfo(path).fileName();
    QMenu menu(this);
    const auto add = [this, &menu](const QString& label, const QString& value) {
        menu.addAction(QStringLiteral("%1\t%2").arg(label, elide(value, kMenuPreviewLength)), this,
                       [this, value] { copyToClipboard(value); });
    };
    add(tr("Absolute Path"), absolute);
    add(tr("File Name"), name);
    add(tr("Path From Content Root"), relative);
    menu.addAction(tr("Reference"), this, [this, path] { copyReference(path); });
    CodeEditor* editor = currentEditor();
    const bool fromEditor = editor != nullptr && editor->hasFocus() && pathKey(editor->filePath()) == pathKey(path);
    const QPoint where = fromEditor ? editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()) : QCursor::pos();
    menu.exec(where);
}

void MainWindow::copyReference(const QString& path) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    const bool python = suffix == "py" || suffix == "pyw" || suffix == "pyi";
    const auto& project = fileIndex_->layout();
    const auto root = python ? project.importRootFor(path) : project.contentRootFor(path);
    CodeEditor* editor = editorForPath(path);
    const int line = editor != nullptr ? editor->textCursor().blockNumber() : -1;
    auto* lsp = editor != nullptr ? editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
    if (lsp == nullptr || !lsp->canListSymbols() || editor->languageId() != "python") {
        // 沒開著的檔案沒有游標：Python 給模組名，其他給相對路徑
        // A file that is not open has no caret: the module for Python, the relative path otherwise.
        const QString reference = line >= 0 ? je::copyReference(root, path, {}, line)
                                  : python  ? pythonModuleName(root, path)
                                            : pathFromRoot(root, path);
        copyToClipboard(reference);
        return;
    }
    lsp->requestSymbols([this, root, path, line](const QList<SymbolEntry>& symbols) {
        copyToClipboard(je::copyReference(root, path, symbols, line));
    });
}

void MainWindow::pasteFromHistory() {
    const QPointer<CodeEditor> editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    auto* dialog = new QuickOpenDialog(this, tr("Paste from history"));
    QList<QuickItem> items;
    for (const QString& text : clipboardHistory()) {
        items.append({elide(text, kClipboardPreviewLength), tr("%n line(s)", nullptr, static_cast<int>(text.count(u'\n')) + 1), text});
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [editor](const QVariant& value) {
        if (editor != nullptr) {
            editor->insertPlainText(value.toString());
            editor->setFocus();
        }
    });
    dialog->popup();
}

void MainWindow::toggleAllToolWindows() {
    const QList<QDockWidget*> docks = findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly);
    QList<QDockWidget*> visible;
    for (QDockWidget* dock : docks) {
        if (dock->isVisible()) {
            visible.append(dock);
        }
    }
    if (!visible.isEmpty()) {
        hiddenDocks_ = visible;
        for (QDockWidget* dock : visible) {
            dock->hide();
        }
    } else {
        for (QDockWidget* dock : std::as_const(hiddenDocks_)) {
            dock->show();
        }
        hiddenDocks_.clear();
    }
    if (CodeEditor* editor = currentEditor()) {
        editor->setFocus();
    }
}

void MainWindow::openInBrowser() {
    if (CodeEditor* editor = currentEditor(); editor != nullptr && !editor->filePath().isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(editor->filePath()));
    }
}

void MainWindow::reloadAllFromDisk() {
    checkFilesChangedOnDisk();
    fileIndex_->refresh();
    statusBar()->showMessage(tr("Synchronized with the disk"), kStatusMessageMs);
}

void MainWindow::checkFilesChangedOnDisk() {
    for (CodeEditor* editor : editors()) {
        onFileChangedOnDisk(editor->filePath());
    }
}

void MainWindow::onFileChangedOnDisk(const QString& path) {
    // 詢問的對話框會跑巢狀事件迴圈，期間分頁可能被關掉 / The question runs a nested event loop, during which the tab can close.
    const QPointer<CodeEditor> editor = editorForPath(path);
    // 存檔時 QSaveFile 會換掉檔案，監看可能因此失效：每次都重新加回去
    // QSaveFile replaces the file on save, which can drop the watch: add it back every time.
    if (QFileInfo::exists(path) && !fileWatcher_->files().contains(path)) {
        fileWatcher_->addPath(path);
    }
    if (editor == nullptr || !editor->changedOnDisk()) {
        return;
    }
    if (editor->document()->isModified()) {
        // 外部程式常連寫兩次：同一個檔案已經在問時不再疊一個對話框
        // External tools often write twice: while this file is already being asked about, do not stack another dialog.
        const QString key = pathKey(path);
        if (diskPrompts_.contains(key)) {
            return;
        }
        diskPrompts_.insert(key);
        const auto answer = QMessageBox::question(
            this, tr("File Changed on Disk"),
            tr("%1 was changed by another program and has unsaved changes here.\nLoad the version on disk?")
                .arg(editor->displayName()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        diskPrompts_.remove(key);
        if (answer != QMessageBox::Yes || editor == nullptr) {
            return;
        }
    }
    QString error;
    if (!editor->reloadFromDisk(&error)) {
        statusBar()->showMessage(tr("Could not reload %1: %2").arg(editor->displayName(), error), kStatusMessageMs);
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tabs_->tabBar() && event->type() == QEvent::MouseButtonRelease) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const int index = tabs_->tabBar()->tabAt(mouse->position().toPoint());
        if (mouse->button() == Qt::MiddleButton && index >= 0) {
            closeTab(index);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::showTabMenu(const QPoint& position) {
    const int index = tabs_->tabBar()->tabAt(position);
    CodeEditor* editor = MarkdownPane::editorIn(tabs_->widget(index));
    if (!editor && index >= 0 && toolOrder_.contains(tabs_->widget(index))) {
        QMenu menu(this);
        QPointer<QWidget> panel = tabs_->widget(index);
        menu.addAction(tr("Return to Tool Window"), this, [this, panel] { dockToolTab(panel, true); });
        menu.exec(tabs_->tabBar()->mapToGlobal(position));
        return;
    }
    if (editor == nullptr) {
        return;
    }
    const QList<CodeEditor*> all = editors();
    QList<CodeEditor*> others = all;
    others.removeAll(editor);
    const QList<CodeEditor*> right = all.mid(index + 1);
    QList<CodeEditor*> unmodified;
    for (CodeEditor* candidate : all) {
        if (!candidate->document()->isModified()) {
            unmodified.append(candidate);
        }
    }
    const auto closeAll = [this](const QList<CodeEditor*>& list) {
        requestCloseTabs(list);
    };
    QMenu menu(this);
    menu.addAction(tr("Close"), this, [this, editor] { closeTab(tabs_->indexOf(MarkdownPane::pageFor(editor))); });
    menu.addAction(tr("Close Other Tabs"), this, [closeAll, others] { closeAll(others); });
    menu.addAction(tr("Close All Tabs"), this, [closeAll, all] { closeAll(all); });
    menu.addAction(tr("Close Tabs to the Right"), this, [closeAll, right] { closeAll(right); });
    menu.addAction(tr("Close Unmodified Tabs"), this, [closeAll, unmodified] { closeAll(unmodified); });
    menu.addSeparator();
    menu.addAction(tr("Copy Path/Reference…"), this, [this, editor] { copyPathPopup(editor->filePath()); });
    menu.addAction(tr("Select in Project"), this, [this, editor] {
        projectDock_->show();
        projectTree_->selectPath(editor->filePath());
    });
    menu.addAction(tr("Reveal in Explorer"), this, [editor] { ProjectView::revealInFileManager(editor->filePath()); });
    menu.exec(tabs_->tabBar()->mapToGlobal(position));
}

void MainWindow::closeTabs(const QList<CodeEditor*>& toClose) {
    // 先複製一份：關分頁會改變分頁清單 / Work on a copy: closing tabs changes the tab list.
    const QList<CodeEditor*> list = toClose;
    for (CodeEditor* editor : list) {
        QWidget* page = MarkdownPane::pageFor(editor);
        const int index = tabs_->indexOf(page);
        if (index < 0) {
            continue;
        }
        if (!editor->filePath().isEmpty()) {
            fileWatcher_->removePath(editor->filePath());
        }
        tabActivation_.remove(editor);
        if (lastEditor_ == editor) {
            history_.record(lastPlace_);
            lastEditor_ = nullptr;
        }
        tabs_->removeTab(index);
        page->deleteLater();
    }
}

void MainWindow::enforceTabLimit() {
    // 像 PyCharm 預設最多 10 個分頁：超過時關掉最久沒用、沒有未存修改的那個
    // Like PyCharm's default of 10 tabs: past the limit, close the least recently used unmodified one.
    const int limit = openSettings()->value(QLatin1StringView(kTabLimitKey), kDefaultTabLimit).toInt();
    if (limit <= 0) {
        return;
    }
    while (editors().size() > limit) {
        CodeEditor* oldest = nullptr;
        for (CodeEditor* editor : editors()) {
            if (editor == currentEditor() || editor->isSaving() || editor->document()->isModified()) {
                continue;
            }
            if (oldest == nullptr || tabActivation_.value(editor) < tabActivation_.value(oldest)) {
                oldest = editor;
            }
        }
        if (oldest == nullptr) {
            return;
        }
        closeTabs({oldest});
    }
}

}  // namespace je
