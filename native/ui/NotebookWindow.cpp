#include "ui/NotebookWindow.h"

#include "core/LspTypes.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/Icons.h"
#include "ui/NotebookOutput.h"
#include "ui/NotebookWidgetView.h"
#include "ui/WidgetHostClient.h"
#include "ui/UiMetrics.h"

#include <QAbstractListModel>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QMenuBar>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {
namespace {

constexpr char kNotebookState[] = "notebook/windowState";
constexpr int kWindowWidth = 1040;
constexpr int kWindowHeight = 680;
constexpr int kCellListWidth = 250;
constexpr int kPreviewDelayMs = 250;
constexpr int kMaxCellCharacters = 256 * 1024;
constexpr int kMaxSessionOutputBytes = 24 * 1024 * 1024;

QString newPath(QWidget* parent, const QString& base) {
    QString path = QFileDialog::getSaveFileName(parent, NotebookWindow::tr("Jupyter Notebook"), base,
                                                QStringLiteral("Jupyter (*.ipynb)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (!path.isEmpty() && !path.endsWith(".ipynb", Qt::CaseInsensitive)) {
        path += QStringLiteral(".ipynb");
    }
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        QMessageBox::warning(parent, NotebookWindow::tr("Jupyter Notebook"), NotebookWindow::tr("Choose an unused notebook name."));
        return {};
    }
    return path;
}

}  // namespace

class NotebookListModel final : public QAbstractListModel {
public:
    NotebookListModel(const Notebook& notebook, QObject* parent) : QAbstractListModel(parent), notebook_(notebook) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(notebook_.cells.size());
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (role == Qt::DisplayRole && index.isValid() && index.row() < rowCount()) {
            return notebook_.cells.at(index.row()).summary();
        }
        return {};
    }

    template<typename Fn>
    void reset(Fn change) {
        beginResetModel();
        change();
        endResetModel();
    }

    void refresh(int row) { emit dataChanged(index(row), index(row)); }

private:
    const Notebook& notebook_;
};

NotebookWindow* NotebookWindow::open(const QString& path, const QString& interpreter, bool create) {
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* notebook = qobject_cast<NotebookWindow*>(widget);
        if (notebook && pathKey(notebook->path_) == pathKey(path)) {
            notebook->showNormal();
            notebook->raise();
            notebook->activateWindow();
            return notebook;
        }
    }
    auto* window = new NotebookWindow(path, interpreter);
    if (create) {
        window->model_->reset([window] { window->notebook_ = Notebook::blank(); });
        window->focusRow(0);
        window->setWindowModified(true);
        window->setPhase(Phase::Editing, tr("New notebook"));
    } else {
        window->load();
    }
    window->show();
    return window;
}

void NotebookWindow::createNotebook(QWidget* parent, const QString& project, const QString& interpreter) {
    const QString path = newPath(parent, project);
    if (!path.isEmpty()) {
        open(path, interpreter, true);
    }
}

NotebookWindow::NotebookWindow(QString path, QString interpreter)
    : interpreter_(std::move(interpreter)), kernel_(this), model_(new NotebookListModel(notebook_, this)), preview_(new QTimer(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setPath(path);
    resize(scaled(kWindowWidth), scaled(kWindowHeight));
    createWorkspace();
    createActions();
    restoreState(openSettings()->value(kNotebookState).toByteArray());
    preview_->setSingleShot(true);
    preview_->setInterval(kPreviewDelayMs);
    connect(preview_, &QTimer::timeout, this, &NotebookWindow::updateOutput);
    connect(&kernel_, &NotebookKernel::completed, this, &NotebookWindow::completed);
    connect(&kernel_, &NotebookKernel::inputRequested, this, [this](const QString& prompt, bool password) {
        bool ok = false;
        const QString text = QInputDialog::getText(this, tr("Cell Input"), prompt.isEmpty() ? tr("Input:") : prompt,
                                                   password ? QLineEdit::Password : QLineEdit::Normal, {}, &ok);
        // 取消時送空字串，儲存格才不會一直等 / Cancelling sends an empty string so the cell never waits forever.
        kernel_.provideInput(ok ? text : QString());
    });
    connect(&kernel_, &NotebookKernel::failed, this, [this](const QString& message) {
        executing_ = -1;
        widgets_.clear();
        widgetView_->showModels({});
        if (phase_ == Phase::Running) {
            setPhase(Phase::Editing, message);
        } else {
            statusBar()->showMessage(message);
            refreshActions();
        }
    });
}

void NotebookWindow::setPath(const QString& path) {
    path_ = QFileInfo(path).absoluteFilePath();
    setWindowTitle(QStringLiteral("%1[*] — %2").arg(QFileInfo(path_).fileName(), tr("Jupyter Notebook")));
    setWindowFilePath(path_);
}

void NotebookWindow::createWorkspace() {
    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    auto* listDock = new QDockWidget(tr("Notebook cells"), this);
    listDock->setObjectName(QStringLiteral("NotebookCellsDock"));
    auto* panel = new QWidget(listDock);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    cellBar_ = new QToolBar(panel);
    createCellActions(cellBar_);
    cells_ = new QListView(panel);
    cells_->setAccessibleName(listDock->windowTitle());
    cells_->setModel(model_);
    cells_->setUniformItemSizes(true);
    cells_->setSpacing(scaled(3));
    layout->addWidget(cellBar_);
    layout->addWidget(cells_, 1);
    listDock->setWidget(panel);
    addDockWidget(Qt::LeftDockWidgetArea, listDock);

    editor_ = new CodeEditor(this);
    editor_->installEventFilter(this);
    editor_->setAccessibleName(tr("Cell source"));
    setCentralWidget(editor_);
    connect(cells_->selectionModel(), &QItemSelectionModel::currentChanged, this, &NotebookWindow::selectCell);
    connect(editor_, &CodeEditor::textChanged, this, &NotebookWindow::editSource);

    auto* outputDock = createOutputDock();
    addDockWidget(Qt::BottomDockWidgetArea, outputDock);
    resizeDocks({listDock}, {scaled(kCellListWidth)}, Qt::Horizontal);
    resizeDocks({outputDock}, {scaled(kWindowHeight / 3)}, Qt::Vertical);
    auto* view = menuBar()->addMenu(tr("&View"));
    view->addAction(listDock->toggleViewAction());
    view->addAction(outputDock->toggleViewAction());
}

QDockWidget* NotebookWindow::createOutputDock() {
    auto* dock = new QDockWidget(tr("Cell output"), this);
    dock->setObjectName(QStringLiteral("NotebookOutputDock"));
    auto* results = new QSplitter(Qt::Vertical, dock);
    results->setChildrenCollapsible(false);
    widgetView_ = new NotebookWidgetView(widgets_, [this](const QString& id, const QJsonObject& message) { kernel_.sendComm(id, message); }, results);
    output_ = new NotebookOutput(results);
    output_->setAccessibleName(dock->windowTitle());
    results->setSizes({scaled(kWindowHeight / 4), scaled(kWindowHeight / 2)});
    dock->setWidget(results);
    connect(widgetView_, &NotebookWidgetView::openInBrowser, this, &NotebookWindow::openWidgetInBrowser);
    connect(widgetView_, &NotebookWidgetView::openLive, this, &NotebookWindow::openWidgetLive);
    widgetView_->setLiveAvailable(!WidgetHostClient::helperPath().isEmpty());
    connect(&kernel_, &NotebookKernel::commReceived, this, [this](const QString& kind, const QJsonObject& content) {
        QString id;
        const auto change = widgets_.apply(kind, content, &id);
        if (change != WidgetStore::Change::None) {
            widgetView_->modelChanged(id, change);
        }
        if (widgetHost_) {
            widgetHost_->forward(kind, content);
        }
    });
    return dock;
}

void NotebookWindow::createCellActions(QToolBar* toolbar) {
    toolbar->addAction(tr("+ Code"), this, [this] { insertCell(NotebookCell::Kind::Code); });
    toolbar->addAction(tr("+ Markdown"), this, [this] { insertCell(NotebookCell::Kind::Markdown); });
    up_ = toolbar->addAction(icon(IconId::ArrowUp), tr("Move cell up"), this, [this] { moveCell(-1); });
    down_ = toolbar->addAction(icon(IconId::ArrowDown), tr("Move cell down"), this, [this] { moveCell(1); });
    remove_ = toolbar->addAction(icon(IconId::Trash), tr("Delete cell"), this, &NotebookWindow::deleteCell);
}

void NotebookWindow::createActions() {
    auto* bar = addToolBar(tr("Jupyter Notebook"));
    bar->setObjectName(QStringLiteral("NotebookToolbar"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    save_ = bar->addAction(icon(IconId::Save), tr("Save"), this, [this] { save(path_, false); });
    save_->setShortcut(QKeySequence::Save);
    saveAs_ = bar->addAction(tr("Save As…"), this, &NotebookWindow::saveAs);
    saveAs_->setShortcut(QKeySequence::SaveAs);
    bar->addSeparator();
    run_ = bar->addAction(icon(IconId::Run, IconTone::Success), tr("Run cell"), this, [this] { run(RunMode::Current); });
    run_->setToolTip(tr("Ctrl+Enter runs this cell. Shift+Enter runs and advances."));
    runAll_ = bar->addAction(tr("Run all"), this, [this] { run(RunMode::All); });
    stop_ = bar->addAction(icon(IconId::Stop, IconTone::Error), tr("Stop kernel"), this, &NotebookWindow::stop);
    clear_ = bar->addAction(tr("Clear outputs"), this, &NotebookWindow::clearOutputs);
    bar->addSeparator();
    python_ = bar->addAction(tr("Python Interpreter"), this, &NotebookWindow::choosePython);
    auto* closeAction = new QAction(this);
    closeAction->setShortcut(QKeySequence::Close);
    connect(closeAction, &QAction::triggered, this, &QWidget::close);
    addAction(closeAction);
}

void NotebookWindow::goToCell(int cell, int line, int column) {
    if (phase_ == Phase::Loading) {
        pendingLocation_ = Location{cell, line, column};
    } else if (cell >= 0 && cell < model_->rowCount()) {
        focusRow(cell);
        editor_->goTo({line, column});
    }
}

void NotebookWindow::load() {
    setPhase(Phase::Loading, tr("Loading notebook…"));
    auto* watcher = new QFutureWatcher<NotebookRead>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const auto result = watcher->result();
        if (!result.error.isEmpty()) {
            setPhase(Phase::Invalid, result.error);
            return;
        }
        model_->reset([&] { notebook_ = result.notebook; });
        diskHash_ = result.diskHash;
        const auto destination = pendingLocation_.value_or(Location{0, 0, 0});
        pendingLocation_.reset();
        focusRow(destination.cell);
        editor_->goTo({destination.line, destination.column});
        setPhase(Phase::Editing, notebook_.isPython() ? tr("Run only notebooks you trust.") : tr("Only Python kernels can run here."));
    });
    watcher->setFuture(QtConcurrent::run(readNotebook, path_));
}

void NotebookWindow::save(const QString& target, bool closeAfterSave) {
    if (phase_ != Phase::Editing) {
        return;
    }
    setPhase(Phase::Saving, tr("Saving notebook…"));
    const QByteArray baseline = target == path_ ? diskHash_ : QByteArray{};
    auto* watcher = new QFutureWatcher<NotebookWrite>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, target, closeAfterSave] {
        watcher->deleteLater();
        const auto result = watcher->result();
        if (!result.error.isEmpty()) {
            setPhase(Phase::Editing, result.error);
            return;
        }
        if (target != path_) {
            kernel_.stop();
            setPath(target);
        }
        diskHash_ = result.diskHash;
        setWindowModified(false);
        setPhase(Phase::Editing, tr("Notebook saved."));
        if (closeAfterSave) {
            close();
        }
    });
    watcher->setFuture(QtConcurrent::run(writeNotebook, target, notebook_, baseline));
}

void NotebookWindow::saveAs() {
    const QString path = newPath(this, QFileInfo(path_).absolutePath());
    if (!path.isEmpty()) {
        save(path, false);
    }
}

void NotebookWindow::setPhase(Phase phase, const QString& message) {
    phase_ = phase;
    statusBar()->showMessage(message);
    refreshActions();
}

void NotebookWindow::refreshActions() {
    const bool editing = phase_ == Phase::Editing;
    const int index = row();
    const bool selected = index >= 0;
    const bool large = selected && notebook_.cells.at(index).source.size() > kMaxCellCharacters;
    save_->setEnabled(editing);
    saveAs_->setEnabled(editing);
    cellBar_->setEnabled(editing);
    up_->setEnabled(index > 0);
    down_->setEnabled(selected && index + 1 < model_->rowCount());
    remove_->setEnabled(selected);
    editor_->setReadOnly(!editing || !selected || large);
    python_->setEnabled(editing && !kernel_.active());
    python_->setToolTip(interpreter_.isEmpty() ? tr("Select Python") : QDir::toNativeSeparators(interpreter_));
    run_->setEnabled(editing && selected && runnable(index));
    runAll_->setEnabled(editing && !notebook_.cells.isEmpty() && notebook_.isPython());
    clear_->setEnabled(editing && !notebook_.cells.isEmpty());
    stop_->setEnabled(kernel_.active());
}

int NotebookWindow::row() const {
    return cells_->currentIndex().row();
}

void NotebookWindow::focusRow(int index) {
    if (model_->rowCount() == 0) {
        selectCell();
    } else {
        cells_->setCurrentIndex(model_->index(qBound(0, index, model_->rowCount() - 1)));
        editor_->setFocus();
    }
}

void NotebookWindow::selectCell() {
    preview_->stop();
    output_->resetOutput();
    const QSignalBlocker block(editor_);
    const int index = row();
    if (index < 0) {
        editor_->clear();
        editor_->setPlaceholderText(tr("Add a code or Markdown cell to begin."));
    } else {
        const auto& cell = notebook_.cells.at(index);
        const bool large = cell.source.size() > kMaxCellCharacters;
        const bool python = cell.kind == NotebookCell::Kind::Code && notebook_.isPython();
        editor_->setLanguage(python ? QStringLiteral("python") : cell.kind == NotebookCell::Kind::Markdown ? QStringLiteral("markdown")
                                                                                                         : QString());
        editor_->setPlaceholderText(large ? tr("Cell is too large to edit or run.") : QString());
        editor_->setPlainText(large ? QString() : cell.source);
        updateOutput();
    }
    refreshActions();
}

void NotebookWindow::editSource() {
    if (phase_ != Phase::Editing || row() < 0 || editor_->isReadOnly()) {
        return;
    }
    auto& cell = notebook_.cells[row()];
    if (cell.source == editor_->currentText()) {
        return;
    }
    cell.source = editor_->currentText();
    setWindowModified(true);
    model_->refresh(row());
    if (cell.kind == NotebookCell::Kind::Markdown) {
        preview_->start();
    }
}

void NotebookWindow::updateOutput() {
    if (row() < 0) {
        return;
    }
    const NotebookCell& cell = notebook_.cells.at(row());
    output_->display(cell);
    QStringList views;
    for (const QJsonValue& output : cell.outputs()) {
        const QString id = WidgetStore::viewModelId(output.toObject().value("data").toObject());
        if (!id.isEmpty() && widgets_.model(id)) {
            views.append(id);
        }
    }
    widgetView_->showModels(views);
}

void NotebookWindow::insertCell(NotebookCell::Kind kind) {
    const int index = row() + 1;
    model_->reset([&] { notebook_.cells.insert(index, NotebookCell::create(kind)); });
    focusRow(index);
    setWindowModified(true);
}

void NotebookWindow::deleteCell() {
    const int index = row();
    if (index < 0 || QMessageBox::question(this, tr("Delete cell"), tr("Delete this cell and its outputs?"),
                                          QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    liveOutputBytes_ -= notebook_.cells.at(index).liveOutputBytes;
    model_->reset([&] { notebook_.cells.removeAt(index); });
    focusRow(index);
    setWindowModified(true);
}

void NotebookWindow::moveCell(int delta) {
    const int index = row();
    if (index < 0 || index + delta < 0 || index + delta >= model_->rowCount()) {
        return;
    }
    model_->reset([&] { notebook_.cells.move(index, index + delta); });
    focusRow(index + delta);
    setWindowModified(true);
}

void NotebookWindow::clearOutputs() {
    if (QMessageBox::question(this, tr("Clear outputs"), tr("Remove outputs and execution counts from all cells?"),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    const int index = row();
    liveOutputBytes_ = 0;
    model_->reset([this] {
        for (auto& cell : notebook_.cells) {
            cell.liveOutputBytes = 0;
            cell.setResult({}, QJsonValue::Null);
        }
    });
    focusRow(index);
    setWindowModified(true);
}

bool NotebookWindow::runnable(int index) const {
    const auto& cell = notebook_.cells.at(index);
    return cell.kind == NotebookCell::Kind::Code && notebook_.isPython() && cell.source.size() <= kMaxCellCharacters;
}

void NotebookWindow::choosePython() {
    const auto path = QFileDialog::getOpenFileName(this, tr("Select Python"), QFileInfo(interpreter_).absolutePath());
    if (!path.isEmpty()) {
        interpreter_ = path;
        refreshActions();
    }
}

void NotebookWindow::run(RunMode mode) {
    if (phase_ != Phase::Editing || (mode != RunMode::All && row() < 0)) {
        return;
    }
    if (mode != RunMode::All && notebook_.cells.at(row()).kind != NotebookCell::Kind::Code) {
        updateOutput();
        if (mode == RunMode::Advance && row() + 1 < model_->rowCount()) {
            focusRow(row() + 1);
        }
        return;
    }
    if (interpreter_.isEmpty()) {
        choosePython();
        if (interpreter_.isEmpty()) {
            return;
        }
    }
    runMode_ = mode;
    runNext(mode == RunMode::All ? 0 : row());
}

void NotebookWindow::runNext(int start) {
    for (int index = start; index < model_->rowCount(); ++index) {
        const auto& cell = notebook_.cells.at(index);
        if (cell.kind != NotebookCell::Kind::Code) {
            continue;
        }
        if (!runnable(index)) {
            setPhase(Phase::Editing, tr("Cannot run cell %1. Check the language and cell size.").arg(index + 1));
            return;
        }
        executing_ = index;
        if (!kernel_.execute(interpreter_, QFileInfo(path_).absolutePath(), cell.source)) {
            executing_ = -1;
            setPhase(Phase::Editing, tr("Could not start the Python kernel."));
            return;
        }
        setPhase(Phase::Running, tr("Running cell %1…").arg(index + 1));
        return;
    }
    setPhase(Phase::Editing, tr("Finished."));
}

void NotebookWindow::completed(const QJsonArray& outputs, const QJsonValue& count, bool ok) {
    if (executing_ < 0 || phase_ != Phase::Running) {
        return;
    }
    const int index = executing_;
    executing_ = -1;
    auto& cell = notebook_.cells[index];
    const int total = liveOutputBytes_ + kernel_.replyBytes() - cell.liveOutputBytes;
    if (total > kMaxSessionOutputBytes) {
        setPhase(Phase::Editing, tr("Output limit reached. Save your work and clear outputs before continuing."));
        return;
    }
    liveOutputBytes_ = total;
    cell.liveOutputBytes = kernel_.replyBytes();
    cell.setResult(outputs, count);
    setWindowModified(true);
    model_->refresh(index);
    if (row() == index) {
        updateOutput();
    }
    if (ok && runMode_ == RunMode::All) {
        runNext(index + 1);
        return;
    }
    if (!ok) {
        focusRow(index);
    } else if (runMode_ == RunMode::Advance && row() == index && index + 1 < model_->rowCount()) {
        focusRow(index + 1);
    }
    setPhase(Phase::Editing, ok ? tr("Finished.") : tr("Cell %1 failed.").arg(index + 1));
}

// 核心用 ipywidgets.embed 匯出目前狀態，再交給系統瀏覽器；瀏覽器裡的互動不會回到核心
// The kernel exports the current state with ipywidgets.embed for the system browser; interaction there does not
// reach the kernel.
void NotebookWindow::openWidgetInBrowser(const QString& modelId) {
    const QString path = QDir(QDir::tempPath()).filePath(QStringLiteral("jeditor-widget-%1.html").arg(modelId));
    const QString script = WidgetStore::embedScript(modelId, path);
    if (script.isEmpty() || !kernel_.runSilently(script)) {
        statusBar()->showMessage(tr("Wait for the running cell to finish, then try again."));
        return;
    }
    auto* once = new QObject(this);
    connect(&kernel_, &NotebookKernel::silentFinished, once, [this, once, path](bool ok, const QString& error) {
        once->deleteLater();
        if (ok) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
            statusBar()->showMessage(tr("Opened a snapshot in the browser. Changes there do not reach the kernel."));
        } else {
            statusBar()->showMessage(tr("Could not export the widget: %1").arg(error));
        }
    });
}

// 核心匯出元件與它依賴的模型狀態，交給 JEditorWidgets 顯示；之後雙方的 comm 訊息都經過這裡
// The kernel exports the widget and the state of the models it uses for JEditorWidgets to show; from then on comm
// messages in both directions pass through here.
void NotebookWindow::openWidgetLive(const QString& modelId) {
    const QString path = QDir(QDir::tempPath()).filePath(QStringLiteral("jeditor-widget-%1.json").arg(modelId));
    const QString script = WidgetStore::stateScript(modelId, path);
    if (script.isEmpty() || !kernel_.runSilently(script)) {
        statusBar()->showMessage(tr("Wait for the running cell to finish, then try again."));
        return;
    }
    if (!widgetHost_) {
        widgetHost_ = new WidgetHostClient(this);
        connect(widgetHost_, &WidgetHostClient::commSend, this, [this](const QString& id, const QJsonObject& payload, const QJsonArray& buffers) {
            kernel_.sendComm(id, payload, buffers);
        });
        connect(widgetHost_, &WidgetHostClient::message, this, [this](const QString& text) { statusBar()->showMessage(text); });
    }
    auto* once = new QObject(this);
    connect(&kernel_, &NotebookKernel::silentFinished, once, [this, once, path, modelId](bool ok, const QString& error) {
        once->deleteLater();
        if (!ok) {
            statusBar()->showMessage(tr("Could not export the widget: %1").arg(error));
            return;
        }
        auto* watcher = new QFutureWatcher<QJsonObject>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, modelId] {
            watcher->deleteLater();
            if (widgetHost_) {
                widgetHost_->show(modelId, QFileInfo(path_).fileName(), watcher->result());
            }
        });
        watcher->setFuture(QtConcurrent::run([path] {
            QFile file(path);
            const QJsonObject spec = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
            file.close();
            QFile::remove(path);
            return spec;
        }));
    });
}

void NotebookWindow::stop() {
    kernel_.stop();
    if (widgetHost_) {
        widgetHost_->stop();
    }
    widgets_.clear();
    widgetView_->showModels({});
    executing_ = -1;
    setPhase(Phase::Editing, tr("Kernel stopped. Run a cell to start a new session."));
}

bool NotebookWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == editor_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            if (key->modifiers() == Qt::ShiftModifier || key->modifiers() == Qt::ControlModifier) {
                run(key->modifiers() == Qt::ShiftModifier ? RunMode::Advance : RunMode::Current);
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void NotebookWindow::closeEvent(QCloseEvent* event) {
    if (phase_ == Phase::Saving) {
        event->ignore();
        return;
    }
    if (phase_ == Phase::Running) {
        if (QMessageBox::question(this, tr("Stop kernel"), tr("Stop the running notebook and close it?")) != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        stop();
    }
    if (isWindowModified()) {
        const auto choice = QMessageBox::question(this, tr("Unsaved Changes"), tr("Save changes to %1?").arg(QFileInfo(path_).fileName()),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (choice != QMessageBox::Discard) {
            event->ignore();
            if (choice == QMessageBox::Save) {
                save(path_, true);
            }
            return;
        }
    }
    kernel_.stop();
    openSettings()->setValue(kNotebookState, saveState());
    event->accept();
}

}  // namespace je
