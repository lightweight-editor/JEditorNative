// MainWindow 的編輯器檢視：視覺輔助、分割編輯器、獨立視窗，以及 PyCharm 其餘的幾個檢視動作
// （Jump to Source、External Documentation、New in This Directory、Text 搜尋）。
// The editor view part of MainWindow: visual aids, split editors, detached windows and PyCharm's
// remaining view actions (Jump to Source, External Documentation, New in This Directory, Text search).

#include "ui/MainWindow.h"

#include "core/ExternalDocs.h"
#include "core/FileIndex.h"
#include "core/TextSearch.h"
#include "ui/CodeEditor.h"
#include "ui/EditorDecorations.h"
#include "ui/EditorLsp.h"
#include "ui/EditorSplit.h"
#include "ui/ProjectView.h"
#include "ui/QuickOpenDialog.h"
#include "ui/UsagePanel.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSaveFile>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kTextSearchDelayMs = 250;
constexpr int kTextSearchMinimum = 2;
constexpr int kTextSearchHits = 300;
constexpr double kDetachedWindowShare = 0.6;

// 焦點所在元件往上找某個類別的祖先 / The nearest ancestor of a widget with this class name.
bool hasAncestor(const QWidget* widget, const char* className) {
    for (; widget != nullptr; widget = widget->parentWidget()) {
        if (widget->inherits(className)) {
            return true;
        }
    }
    return false;
}

}  // namespace

void MainWindow::createEditorViewFeatures() {
    RunGutter::Hooks hooks;
    hooks.run = [this](const RunConfig& config, bool debug) { debug ? debugConfig(config) : runConfig(config); };
    decorations_ = new EditorDecorations(hooks, this);
    connect(decorations_, &EditorDecorations::findUsagesRequested, this, [this](CodeEditor* view) {
        usages_->findReferences(view, view->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly));
    });
    split_ = new EditorSplitGroups(tabs_, [this](CodeEditor* view) { setupSplitView(view); }, centralWidget());
    // 分割器取代主要分頁群組在版面裡的位置 / The splitter takes the main tab group's place in the layout.
    static_cast<QVBoxLayout*>(centralWidget()->layout())->insertWidget(0, split_->splitter(), 1);
    connect(split_, &EditorSplitGroups::activeChanged, this, &MainWindow::onCurrentTabChanged);
    connect(projectTree_, &ProjectView::splitOpenRequested, this, &MainWindow::openInRightSplit);
}

void MainWindow::setupSplitView(CodeEditor* view) {
    CodeEditor* primary = view->primaryEditor();
    if (primary->isLoading()) {
        // 載入完才知道有沒有語言功能 / Whether it has language features is known only after loading.
        connect(primary, &CodeEditor::fileLoaded, view, [this, view] { setupSplitView(view); }, Qt::SingleShotConnection);
        return;
    }
    if (primary->isLargeFile()) {
        view->setBreakpointStore(breakpoints_);
        return;
    }
    auto* owner = primary->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly);
    auto* lsp = new EditorLsp(view, lsp_, owner);
    connect(view, &CodeEditor::largeFileModeEntered, lsp, &QObject::deleteLater);
    connect(lsp, &EditorLsp::locationRequested, this, &MainWindow::openLocation);
    connect(lsp, &EditorLsp::workspaceEditRequested, this, &MainWindow::applyWorkspaceEdit);
    connect(lsp, &EditorLsp::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    view->setBreakpointStore(breakpoints_);
    view->setDiagnostics(primary->diagnostics());
    view->setLineChanges(primary->lineChanges());
    connect(view, &CodeEditor::cursorMoved, this, [this](int line, int column) {
        positionLabel_->setText(tr("Ln %1, Col %2").arg(line + 1).arg(column + 1));
    });
    decorations_->attach(view, lsp);
}

void MainWindow::addEditorViewActions(QMenu* view) {
    QMenu* tabsMenu = view->addMenu(tr("Editor Tabs"));
    addAction(tabsMenu, tr("Split Right"), QKeySequence(), [this] { splitCurrent(Qt::Horizontal); });
    addAction(tabsMenu, tr("Split Down"), QKeySequence(), [this] { splitCurrent(Qt::Vertical); });
    addAction(tabsMenu, tr("Unsplit"), QKeySequence(), [this] { split_->closeActiveView(); });
    addAction(tabsMenu, tr("Unsplit All"), QKeySequence(), [this] { split_->closeAllViews(); });
    addAction(tabsMenu, tr("Move to Opposite Group"), QKeySequence(), [this] { moveToOppositeGroup(); });
    addAction(tabsMenu, tr("Open in New Window"), QKeySequence(Qt::SHIFT | Qt::Key_F4), [this] { openInNewWindow(); });
    QMenu* aids = view->addMenu(tr("Editor Appearance"));
    const auto toggle = [this, aids](const QString& text, bool EditorViewOptions::*member) {
        QAction* action = aids->addAction(text);
        action->setCheckable(true);
        action->setChecked(decorations_->options().*member);
        connect(action, &QAction::toggled, this, [this, member](bool on) {
            EditorViewOptions options = decorations_->options();
            options.*member = on;
            decorations_->setOptions(options);
        });
        connect(decorations_, &EditorDecorations::optionsChanged, action,
                [this, action, member] { action->setChecked(decorations_->options().*member); });
    };
    toggle(tr("Show Whitespaces"), &EditorViewOptions::showWhitespace);
    toggle(tr("Show Line Numbers"), &EditorViewOptions::showLineNumbers);
    toggle(tr("Show Indent Guides"), &EditorViewOptions::indentGuides);
    toggle(tr("Show Method Separators"), &EditorViewOptions::methodSeparators);
    toggle(tr("Breadcrumbs"), &EditorViewOptions::breadcrumbs);
    toggle(tr("Sticky Lines"), &EditorViewOptions::stickyLines);
    toggle(tr("Minimap"), &EditorViewOptions::minimap);
    toggle(tr("Inlay Hints"), &EditorViewOptions::inlayHints);
    toggle(tr("Run Markers in Gutter"), &EditorViewOptions::runGutter);
    toggle(tr("Check Spelling"), &EditorViewOptions::spelling);
    toggle(tr("Language Injection"), &EditorViewOptions::injections);
    toggle(tr("Code Vision: Python Usages"), &EditorViewOptions::codeVision);
    addEditorViewNavigation(view);
    addViewModeActions(view);
}

void MainWindow::addEditorViewNavigation(QMenu* view) {
    addAction(view, tr("Jump to Source"), QKeySequence(Qt::Key_F4), [this] { jumpToSource(); });
    addAction(view, tr("External Documentation"), QKeySequence(Qt::SHIFT | Qt::Key_F1), [this] { externalDocumentation(); });
    addAction(view, tr("New in This Directory…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Insert), [this] { newInThisDirectory(); });
    addAction(view, tr("Search Text in Project…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_E), [this] { searchText(); });
    const auto complete = [this] {
        if (EditorLsp* lsp = currentLsp()) {
            lsp->requestCompletion(true);
        }
    };
    addAction(view, tr("Second Basic Completion"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Space), complete);
    addAction(view, tr("Type-Matching Completion"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Space), complete);
    addAction(view, tr("Dump Lookup Element Weights to Log"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_W), [this] {
        const EditorLsp* lsp = currentLsp();
        const QString weights = lsp ? lsp->completionWeights() : QString();
        if (weights.isEmpty()) {
            statusBar()->showMessage(tr("Open completion to inspect the ranking."), kStatusMessageMs);
            return;
        }
        appendLog(weights);
        statusBar()->showMessage(tr("Completion ranking written to Log."), kStatusMessageMs);
    });
}

void MainWindow::splitCurrent(Qt::Orientation orientation) {
    if (CodeEditor* editor = currentEditor()) {
        split_->openView(editor, orientation);
    }
}

void MainWindow::openInRightSplit(const QString& path) {
    if (CodeEditor* editor = openFile(path)) {
        split_->openView(editor, split_->isSplit() ? split_->orientation() : Qt::Horizontal);
    }
}

void MainWindow::moveToOppositeGroup() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    // 第二個群組只放檢視：從那裡移回來就是關掉檢視、回到主要群組的分頁
    // The second group only holds views: moving back closes the view and returns to the main tab.
    if (editor->isSecondaryView()) {
        CodeEditor* primary = editor->primaryEditor();
        split_->closeActiveView();
        openFile(primary->filePath());
        return;
    }
    split_->openView(editor, split_->isSplit() ? split_->orientation() : Qt::Horizontal);
}

void MainWindow::openInNewWindow() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    CodeEditor* primary = editor->isSecondaryView() ? editor->primaryEditor() : editor;
    // 獨立視窗裡也是同一份文件的檢視，主要編輯器關掉時一起消失
    // The detached window holds another view of the same document and goes away with the primary.
    auto* window = new QWidget(nullptr, Qt::Window);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(primary->displayName());
    auto* layout = new QVBoxLayout(window);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* view = new CodeEditor(primary, window);
    layout->addWidget(view);
    setupSplitView(view);
    connect(view, &QObject::destroyed, window, &QWidget::close);
    window->resize(size() * kDetachedWindowShare);
    view->setTextCursor(primary->textCursor());
    window->show();
    view->centerCursor();
}

void MainWindow::jumpToSource() {
    QWidget* focus = QApplication::focusWidget();
    // 在編輯器裡 F4 是跳到宣告，和 PyCharm 一樣 / In the editor F4 jumps to the declaration, as in PyCharm.
    if (auto* editor = qobject_cast<CodeEditor*>(focus)) {
        if (EditorLsp* lsp = currentLsp()) {
            lsp->goToDefinition(editor->textCursor().position());
        }
        return;
    }
    auto* items = qobject_cast<QAbstractItemView*>(focus);
    if (items == nullptr || !items->currentIndex().isValid()) {
        return;
    }
    // 各面板用不同的訊號開啟項目：多數是 activated，Tests 用雙擊，Structure 用單擊
    // Panels open items on different signals: most on activated, Tests on double-click, Structure on click.
    const QModelIndex index = items->currentIndex();
    if (hasAncestor(focus, "je::TestsPanel")) {
        emit items->doubleClicked(index);
    } else if (hasAncestor(focus, "je::StructurePanel")) {
        emit items->clicked(index);
    } else {
        emit items->activated(index);
    }
}

void MainWindow::externalDocumentation() {
    CodeEditor* editor = currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr) {
        return;
    }
    const QString word = editor->wordAt(editor->textCursor());
    const bool python = editor->languageId() == "python";
    if (lsp == nullptr) {
        if (python && !word.isEmpty()) {
            QDesktopServices::openUrl(pythonDocsSearchUrl(word));
        }
        return;
    }
    lsp->requestDefinition(editor->textCursor().position(), [this, word, python](const QList<LspLocation>& locations) {
        QUrl url = locations.isEmpty() ? QUrl() : externalDocumentationUrl(locations.first().path, word);
        if (url.isEmpty() && python && !word.isEmpty()) {
            url = pythonDocsSearchUrl(word);
        }
        if (url.isEmpty()) {
            statusBar()->showMessage(tr("No external documentation for %1").arg(word), kStatusMessageMs);
            return;
        }
        QDesktopServices::openUrl(url);
    });
}

void MainWindow::newInThisDirectory() {
    CodeEditor* editor = currentEditor();
    const QString directory = editor != nullptr && !editor->filePath().isEmpty() ? QFileInfo(editor->filePath()).absolutePath()
                                                                                 : projectRoot_;
    if (directory.isEmpty()) {
        return;
    }
    QMenu menu(this);
    menu.addAction(tr("File…"), this, [this, directory] { createInDirectory(directory, QString()); });
    menu.addAction(tr("Python File…"), this, [this, directory] { createInDirectory(directory, QStringLiteral("py")); });
    menu.addAction(tr("Directory…"), this, [this, directory] {
        const QString name = QInputDialog::getText(this, tr("New Directory"), tr("Name:")).trimmed();
        if (!name.isEmpty() && !QDir(directory).mkpath(name)) {
            QMessageBox::warning(this, tr("New Directory"), tr("Could not create %1.").arg(name));
        }
    });
    const QPoint where = editor != nullptr ? editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()) : QCursor::pos();
    menu.exec(where);
}

void MainWindow::createInDirectory(const QString& directory, const QString& suffix) {
    QString name = QInputDialog::getText(this, suffix.isEmpty() ? tr("New File") : tr("New Python File"), tr("Name:")).trimmed();
    if (name.isEmpty()) {
        return;
    }
    if (!suffix.isEmpty() && QFileInfo(name).suffix().isEmpty()) {
        name += u'.' + suffix;
    }
    const QString path = QDir(directory).filePath(name);
    QSaveFile file(path);
    if (QFileInfo::exists(path) || !file.open(QIODevice::WriteOnly) || !file.commit()) {
        QMessageBox::warning(this, tr("New File"), tr("Could not create %1.").arg(name));
        return;
    }
    openFile(path);
}

void MainWindow::searchText() {
    if (!fileIndex_->isReady()) {
        statusBar()->showMessage(tr("Still indexing project files…"), kStatusMessageMs);
        return;
    }
    // 打字停下來才在背景搜尋專案檔案的內容，結果陸續換進清單
    // Once typing pauses, the project's file contents are searched on a worker thread and the hits
    // replace the list.
    auto* dialog = new QuickOpenDialog(this, tr("Text in project files"));
    dialog->setKeepOrder(true);
    auto* search = new ProjectSearch(dialog);
    search->setTaskTitle(tr("Text in project files"));
    connect(fileIndex_, &FileIndex::rebuilding, dialog, &QDialog::reject);
    connect(search, &ProjectSearch::cancelled, dialog, &QDialog::reject);
    auto* timer = new QTimer(dialog);
    timer->setSingleShot(true);
    timer->setInterval(kTextSearchDelayMs);
    connect(dialog, &QuickOpenDialog::queryChanged, timer, [timer, search] {
        search->cancel();
        timer->start();
    });
    const auto started = std::make_shared<quint64>();
    connect(timer, &QTimer::timeout, dialog, [this, dialog, search, started] {
        const QString query = dialog->query();
        if (query.size() < kTextSearchMinimum) {
            return;
        }
        QString error;
        if (const std::optional<QRegularExpression> pattern = buildSearchPattern({query, false, false, false}, &error)) {
            *started = dialog->queryRevision();
            search->start(fileIndex_->root(), fileIndex_->files(), *pattern);
        }
    });
    connect(search, &ProjectSearch::finished, dialog, [this, dialog, started](const QList<SearchHit>& hits, bool) {
        const quint64 revision = *started;
        if (revision != dialog->queryRevision()) {
            return;
        }
        QList<QuickItem> items;
        const QDir root(projectRoot_);
        for (const SearchHit& hit : hits.mid(0, kTextSearchHits)) {
            items.append({hit.lineText.trimmed(), QStringLiteral("%1:%2").arg(hit.path).arg(hit.line + 1),
                          QVariantList{root.filePath(hit.path), hit.line, hit.column}});
        }
        dialog->setQuerySource(revision, QuickSource::fromItems(items));
    });
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const QVariantList place = value.toList();
        if (place.size() == 3) {
            openLocation(place[0].toString(), {place[1].toInt(), place[2].toInt()});
        }
    });
    dialog->popup();
}

void MainWindow::saveSplitSession(QSettings& settings, const QString& group) const {
    settings.setValue(group + QStringLiteral("/splitFiles"), split_->viewPaths());
    settings.setValue(group + QStringLiteral("/splitVertical"), split_->orientation() == Qt::Vertical);
}

void MainWindow::restoreSplitSession(const QSettings& settings, const QString& group) {
    split_->closeAllViews();
    const Qt::Orientation orientation =
        settings.value(group + QStringLiteral("/splitVertical")).toBool() ? Qt::Vertical : Qt::Horizontal;
    for (const QString& path : settings.value(group + QStringLiteral("/splitFiles")).toStringList()) {
        if (CodeEditor* primary = editorForPath(path)) {
            split_->openView(primary, orientation);
        }
    }
}

}  // namespace je
