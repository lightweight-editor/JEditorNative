#include "ui/ProjectView.h"
#include "ui/Icons.h"
#include "ui/ItemViewKeys.h"

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"
#include "core/ProjectFileChange.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/ProjectStructurePage.h"
#include "ui/Theme.h"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QThreadPool>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>

namespace je {

class ProjectModel : public QFileSystemModel {
public:
    using QFileSystemModel::QFileSystemModel;

    void setMarks(const ProjectLayout& project) {
        marks_.clear();
        for (const auto& folder : project.folders()) {
            marks_.insert(pathKey(folder.path), folder.role);
        }
    }

    /// 檔案可以拖到終端機、編輯區或其他程式，但只能複製，免得被搬走
    /// Files can be dragged to a terminal, the editors or other programs, but only as a copy, so that none is moved away.
    Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }

    QVariant data(const QModelIndex& index, int role) const override {
        if (index.column() == 0 && role == Qt::DecorationRole) {
            // 自己的圖示：不向系統要圖示，大資料夾捲動時也不會卡 / Own icons: the shell is never asked, so large folders scroll smoothly.
            return isDir(index) ? folderIcon() : je::fileIcon(fileName(index));
        }
        if (index.column() == 0 && !marks_.isEmpty() && (role == Qt::ForegroundRole || role == Qt::DisplayRole)) {
            const auto mark = marks_.constFind(pathKey(filePath(index)));
            if (mark != marks_.cend()) {
                if (role == Qt::DisplayRole) {
                    return fileName(index) + QStringLiteral("  ·  ") + folderRoleName(mark.value());
                }
                const auto& theme = currentTheme();
                if (*mark == FolderRole::Excluded) {
                    return theme.mutedForeground;
                }
                return *mark == FolderRole::Tests ? theme.vcsAdded : theme.accent;
            }
        }
        return QFileSystemModel::data(index, role);
    }

private:
    QHash<QString, FolderRole> marks_;
};

namespace {

using Change = ProjectFileChange::Kind;
using Outcome = ProjectFileResult::Outcome;

// 同一檔案的樹狀操作依使用者提交順序執行，避免兩次新增互相覆蓋。
// Serialize tree mutations so two queued creations cannot replace each other.

bool isPythonFile(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QStringLiteral("py") || suffix == QStringLiteral("pyw");
}

// pytest 會收集的檔案：test_*.py 與 *_test.py；資料夾一律可以跑
// Files pytest collects: test_*.py and *_test.py; any folder can be run.
bool isTestTarget(const QString& path) {
    const QFileInfo info(path);
    if (info.isDir()) {
        return true;
    }
    const QString name = info.fileName();
    return name.endsWith(QStringLiteral(".py"))
           && (name.startsWith(QStringLiteral("test_")) || name.endsWith(QStringLiteral("_test.py")));
}

bool isBrowserFile(const QString& path) {
    static const QStringList suffixes = {"html", "htm", "svg", "xhtml"};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}

}  // namespace

ProjectView::ProjectView(QWidget* parent) : QTreeView(parent), roots_(new QComboBox(this)) {
    roots_->setObjectName("ProjectRoots");
    roots_->setAccessibleName(tr("Project folders"));
    roots_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    roots_->hide();
    connect(roots_, &QComboBox::currentIndexChanged, this, &ProjectView::browseRoot);
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    activateOnReturn(this);
    connect(this, &QTreeView::activated, this, [this](const QModelIndex& index) {
        const QString path = pathAt(index);
        if (!path.isEmpty() && QFileInfo(path).isFile()) {
            emit fileActivated(path);
        }
    });
}

ProjectView::~ProjectView() = default;

QWidget* ProjectView::createPanel() {
    auto* panel = new QWidget(parentWidget());
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(roots_);
    layout->addWidget(this, 1);
    return panel;
}

void ProjectView::setProject(const ProjectLayout& project) {
    if (project_.root() != project.root()) {
        emit leavingProject();
    }
    const auto previous = project_.root() == project.root() ? roots_->currentData() : QVariant();
    project_ = project;
    const QSignalBlocker blocker(roots_);
    roots_->clear();
    const auto paths = project.roots();
    QHash<QString, int> counts;
    for (const auto& path : paths) {
        ++counts[QFileInfo(path).fileName().toCaseFolded()];
    }
    for (const auto& path : paths) {
        const auto name = QFileInfo(path).fileName();
        const bool showPath = name.isEmpty() || counts.value(name.toCaseFolded()) > 1;
        roots_->addItem(showPath ? QDir::toNativeSeparators(path) : name, path);
        roots_->setItemData(roots_->count() - 1, QDir::toNativeSeparators(path), Qt::ToolTipRole);
    }
    roots_->setVisible(roots_->count() > 1);
    if (project.root().isEmpty()) {
        setModel(nullptr);
        if (model_) {
            model_->deleteLater();
            model_ = nullptr;
        }
        return;
    }
    // 所有根目錄共用延後載入的模型，切換時僅改變顯示範圍。
    // All roots share one lazy filesystem model. Selection only changes the visible subtree.
    if (!model_) {
        model_ = new ProjectModel(this);
        model_->setReadOnly(true);
        model_->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
        setModel(model_);
        for (int column = 1; column < model_->columnCount(); ++column) {
            hideColumn(column);
        }
    }
    model_->setMarks(project);
    roots_->setCurrentIndex(std::max(0, roots_->findData(previous)));
    browseRoot();
}

void ProjectView::browseRoot() {
    const auto path = roots_->currentData().toString();
    if (!model_ || path.isEmpty()) {
        return;
    }
    roots_->setToolTip(QDir::toNativeSeparators(path));
    const auto index = model_->setRootPath(path);
    const bool available = index.isValid() && pathKey(model_->filePath(index)) == pathKey(path);
    if (!available || rootIndex() != index) {
        // 切換根目錄後，Del 或 F2 不能操作剛剛隱藏的選取項目。
        // Del and F2 must never act on an invisible selection from the previous root.
        selectionModel()->clear();
    }
    setVisible(available);
    if (available) {
        setRootIndex(index);
        viewport()->update();
    } else {
        emit message(tr("Folder unavailable: %1").arg(QDir::toNativeSeparators(path)));
    }
}

QString ProjectView::pathAt(const QModelIndex& index) const {
    return model_ != nullptr && index.isValid() ? model_->filePath(index) : QString();
}

QString ProjectView::selectedPath() const {
    return pathAt(currentIndex());
}

QString ProjectView::directoryFor(const QString& path) const {
    if (path.isEmpty()) {
        return roots_->currentData().toString();
    }
    const QFileInfo info(path);
    return info.isDir() ? info.absoluteFilePath() : info.absolutePath();
}

bool ProjectView::directPath(const QModelIndex& index) const {
    for (auto item = index.isValid() ? index : rootIndex(); item.isValid(); item = item.parent()) {
        const auto info = model_->fileInfo(item);
        if (info.isSymLink() || info.isJunction() || info.isShortcut()) {
            return false;
        }
        if (item == rootIndex()) {
            return true;
        }
    }
    return false;
}

void ProjectView::selectPath(const QString& path) {
    if (model_ == nullptr || path.isEmpty()) {
        return;
    }
    const int target = roots_->findData(project_.root());
    int selected = target;
    if (!project_.inPrimaryRoot(path)) {
        selected = -1;
        for (int i = 0; i < roots_->count(); ++i) {
            const auto relative = QDir(roots_->itemData(i).toString()).relativeFilePath(path);
            if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../")) {
                selected = i;
                break;
            }
        }
    }
    if (selected < 0) {
        return;
    }
    roots_->setCurrentIndex(selected);
    const QModelIndex index = model_->index(path);
    if (!index.isValid()) {
        return;
    }
    // 展開所有上層，捲到它並選取 / Expand every ancestor, scroll to it and select it.
    for (QModelIndex parent = index.parent(); parent.isValid() && parent != rootIndex(); parent = parent.parent()) {
        expand(parent);
    }
    setCurrentIndex(index);
    scrollTo(index, QAbstractItemView::PositionAtCenter);
}

void ProjectView::revealInFileManager(const QString& path) {
#ifdef Q_OS_WIN
    // explorer 的 /select 參數要自己加引號，所以用原生參數；仍然不經過殼層
    // explorer's /select argument needs its own quoting, hence native arguments; still no shell.
    QProcess process;
    process.setProgram(QStringLiteral("explorer.exe"));
    process.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(path)));
    process.startDetached();
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

void ProjectView::contextMenuEvent(QContextMenuEvent* event) {
    const QModelIndex index = indexAt(event->pos());
    if (index.isValid()) {
        setCurrentIndex(index);
    }
    const QString path = index.isValid() ? pathAt(index) : roots_->currentData().toString();
    if (path.isEmpty()) {
        return;
    }
    QMenu menu(this);
    const bool direct = directPath(index);
    const bool writable = direct && project_.inPrimaryRoot(path);
    if (writable) {
        addCreateActions(&menu, directoryFor(path));
        menu.addSeparator();
    }
    addPathActions(&menu, path, direct);
    if (menuExtender_ && writable) {
        menuExtender_(&menu, path);
    }
    menu.exec(event->globalPos());
}

void ProjectView::addCreateActions(QMenu* menu, const QString& directory) {
    QMenu* create = menu->addMenu(tr("New"));
    create->addAction(tr("File…"), this, [this, directory] { createFile(directory, QString()); });
    create->addAction(tr("Python File…"), this, [this, directory] { createFile(directory, QStringLiteral("py")); });
    create->addAction(tr("Directory…"), this, [this, directory] { createDirectory(directory); });
}

void ProjectView::addPathActions(QMenu* menu, const QString& path, bool direct) {
    const QFileInfo info(path);
    const bool isRoot = pathKey(path) == pathKey(root());
    if (info.isFile() && isPythonFile(path)) {
        menu->addAction(tr("Run '%1'").arg(info.fileName()), this, [this, path] { emit runRequested(path); });
    }
    if (isTestTarget(path)) {
        menu->addAction(tr("Run pytest in '%1'").arg(info.fileName()), this, [this, path] { emit testsRequested(path); });
    }
    menu->addAction(tr("Copy Path/Reference…"), this, [this, path] { emit copyPathRequested(path); });
    if (info.isFile()) {
        menu->addAction(tr("Show Local History…"), this, [this, path] { emit localHistoryRequested(path); });
    }
    // 照 PyCharm 把外部開啟的方式收進 Open In 子選單 / As in PyCharm, the ways to open elsewhere share an Open In submenu.
    QMenu* openIn = menu->addMenu(tr("Open In"));
    openIn->addAction(tr("Reveal in Explorer"), this, [path] { revealInFileManager(path); });
    openIn->addAction(tr("Open in Terminal"), this, [this, path] { emit terminalRequested(directoryFor(path)); });
    if (isBrowserFile(path)) {
        openIn->addAction(tr("Open in Browser"), this, [path] { QDesktopServices::openUrl(QUrl::fromLocalFile(path)); });
    }
    menu->addSeparator();
    if (!isRoot && direct && project_.inPrimaryRoot(path)) {
        addRefactorActions(menu, path);
        menu->addAction(tr("Rename…"), this, [this, path] { renamePath(path); });
        menu->addAction(tr("Delete…"), this, [this, path] { deletePath(path); });
        menu->addAction(tr("Add to .gitignore"), this, [this, path] { submit({Change::Ignore, path}); });
    }
    if (info.isDir() && !isRoot && direct) {
        addFolderActions(menu, path);
    }
}

void ProjectView::addRefactorActions(QMenu* menu, const QString& path) {
    QAction* copy = menu->addAction(tr("Copy…"), this, [this, path] { emit refactorRequested(QStringLiteral("copy"), path); });
    copy->setShortcut(QKeySequence(Qt::Key_F5));
    if (!isPythonModule(path)) {
        return;
    }
    // 模組改名或搬移時由 rope 一併更新 import / rope updates the imports when a module is renamed or moved.
    QMenu* refactor = menu->addMenu(tr("Refactor"));
    const QFileInfo item(path);
    if (item.isDir()) {
        refactor->addAction(tr("Convert to Python Module"), this,
                            [this, path] { emit refactorRequested(QStringLiteral("to_module"), path); });
    } else if (item.suffix() == QStringLiteral("py") && item.fileName() != QStringLiteral("__init__.py")) {
        refactor->addAction(tr("Convert to Python Package"), this,
                            [this, path] { emit refactorRequested(QStringLiteral("to_package"), path); });
    }
    refactor->addAction(tr("Rename Module (Update Imports)…"), this,
                        [this, path] { emit refactorRequested(QStringLiteral("rename_module"), path); });
    refactor->addAction(tr("Move Module…"), this, [this, path] { emit refactorRequested(QStringLiteral("move_module"), path); })
        ->setShortcut(QKeySequence(Qt::Key_F6));
    refactor->addAction(tr("Safe Delete…"), this, [this, path] { emit refactorRequested(QStringLiteral("safe_delete"), path); })
        ->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Delete));
}

bool ProjectView::isPythonModule(const QString& path) {
    const QFileInfo info(path);
    return info.isDir() ? QFileInfo::exists(QDir(path).filePath(QStringLiteral("__init__.py"))) : isPythonFile(path);
}

bool ProjectView::handleRefactorKey(QKeyEvent* event, const QString& path) {
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    if (event->key() == Qt::Key_F5 && modifiers == Qt::NoModifier) {
        emit refactorRequested(QStringLiteral("copy"), path);
        return true;
    }
    if (event->key() == Qt::Key_F6 && modifiers == Qt::NoModifier && isPythonModule(path)) {
        emit refactorRequested(QStringLiteral("move_module"), path);
        return true;
    }
    if (event->key() == Qt::Key_Delete && modifiers == Qt::AltModifier && isPythonModule(path)) {
        emit refactorRequested(QStringLiteral("safe_delete"), path);
        return true;
    }
    return false;
}

bool ProjectView::event(QEvent* event) {
    // F2 在編輯器是「下一個錯誤」，在專案樹裡仍是改名：先接下這個鍵，視窗的快捷鍵就不會搶走
    // F2 is Next Highlighted Error in the editor but still renames in the project tree: claim the key
    // first so the window shortcut does not take it.
    // F5、F6、Alt+Delete 在編輯器是重構，在專案樹裡是複製、搬移模組與安全刪除，一樣先接下
    // F5, F6 and Alt+Delete are refactorings in the editor and copy, move module and safe delete in the
    // project tree, so they are claimed here too.
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers modifiers = key->modifiers() & ~Qt::KeypadModifier;
        const bool plain = modifiers == Qt::NoModifier;
        if ((plain && (key->key() == Qt::Key_F2 || key->key() == Qt::Key_F5 || key->key() == Qt::Key_F6))
            || (modifiers == Qt::AltModifier && key->key() == Qt::Key_Delete)) {
            event->accept();
            return true;
        }
    }
    return QTreeView::event(event);
}

void ProjectView::keyPressEvent(QKeyEvent* event) {
    const QString path = selectedPath();
    if (!path.isEmpty() && pathKey(path) != pathKey(root())) {
        const auto key = event->key();
        const bool changesFiles = key == Qt::Key_F2 || key == Qt::Key_F5 || key == Qt::Key_F6 || key == Qt::Key_Delete;
        if (changesFiles && (!project_.inPrimaryRoot(path) || !directPath(currentIndex()))) {
            event->accept();
            return;
        }
        if (handleRefactorKey(event, path)) {
            return;
        }
        // Shift+Enter 在旁邊的分割群組開檔（PyCharm 的 Open in Right Split）
        // Shift+Enter opens the file in the split group beside (PyCharm's Open in Right Split).
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (enter && event->modifiers() == Qt::ShiftModifier && QFileInfo(path).isFile()) {
            emit splitOpenRequested(path);
            return;
        }
        if (event->key() == Qt::Key_Delete && event->modifiers() == Qt::NoModifier) {
            deletePath(path);
            return;
        }
        // PyCharm 在專案樹裡用 Shift+F6 改名 / PyCharm renames with Shift+F6 in the project tree.
        if ((event->key() == Qt::Key_F6 && event->modifiers() == Qt::ShiftModifier) || event->key() == Qt::Key_F2) {
            renamePath(path);
            return;
        }
    }
    QTreeView::keyPressEvent(event);
}

void ProjectView::createFile(const QString& directory, const QString& suffix) {
    const QString title = suffix.isEmpty() ? tr("New File") : tr("New Python File");
    QString name = QInputDialog::getText(this, title, tr("Name (may include sub-folders):")).trimmed();
    if (name.isEmpty()) {
        return;
    }
    if (!suffix.isEmpty() && QFileInfo(name).suffix().isEmpty()) {
        name += u'.' + suffix;
    }
    submit({Change::NewFile, directory, name, initialContent(name)});
}

QByteArray ProjectView::initialContent(const QString& path) const {
    // 新的 Python 檔用 Settings › Editor 的檔案範本（預設是空的）；使用者名稱只取作業系統帳號名稱
    // A new Python file uses the file template from Settings › Editor (empty by default); the user
    // name is only the operating-system account name.
    if (!isPythonFile(path)) {
        return {};
    }
    const QString text = openSettings()->value(QLatin1StringView(settings_keys::kPythonFileTemplate)).toString();
    if (text.isEmpty()) {
        return {};
    }
    const QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    const TemplateContext context{QFileInfo(path).completeBaseName(), QFileInfo(root()).fileName(), user,
                                  QDateTime::currentDateTime()};
    return expandFileTemplate(text, context).toUtf8();
}

void ProjectView::createDirectory(const QString& directory) {
    const QString name = QInputDialog::getText(this, tr("New Directory"), tr("Name (may include sub-folders):")).trimmed();
    if (name.isEmpty()) {
        return;
    }
    submit({Change::NewDirectory, directory, name});
}

void ProjectView::renamePath(const QString& path) {
    const QFileInfo info(path);
    const auto modified = info.lastModified();
    bool accepted = false;
    const QString name =
        QInputDialog::getText(this, tr("Rename"), tr("New name:"), QLineEdit::Normal, info.fileName(), &accepted).trimmed();
    if (!accepted || name.isEmpty() || name == info.fileName()) {
        return;
    }
    submit({Change::Rename, path, name, {}, modified});
}

void ProjectView::deletePath(const QString& path) {
    const QFileInfo info(path);
    const auto modified = info.lastModified();
    const QString question = info.isDir() ? tr("Move the folder %1 and everything in it to the Recycle Bin?")
                                          : tr("Move %1 to the Recycle Bin?");
    if (QMessageBox::question(this, tr("Delete"), question.arg(info.fileName())) != QMessageBox::Yes) {
        return;
    }
    submit({Change::Trash, path, {}, {}, modified});
}

void ProjectView::addFolderActions(QMenu* menu, const QString& path) {
    auto* mark = menu->addMenu(tr("Mark Directory as"));
    const auto current = project_.roleAt(path);
    const bool topLevel = project_.roots().contains(path, Qt::CaseInsensitive);
    for (const auto role : {FolderRole::Content, FolderRole::Sources, FolderRole::Tests, FolderRole::Excluded}) {
        if (role == FolderRole::Excluded && topLevel) {
            continue;
        }
        auto* action = mark->addAction(folderRoleName(role), this, [this, path, role, project = project_]() mutable {
            if (project_ == project && project.mark(path, role)) {
                emit layoutEdited(project);
            }
        });
        action->setCheckable(true);
        action->setChecked(current == role);
        action->setEnabled(current != role);
    }
    if (current) {
        mark->addSeparator();
        mark->addAction(topLevel ? tr("Detach Root") : tr("Unmark Directory"), this,
                        [this, path, project = project_]() mutable {
                            if (project_ == project && project.remove(path)) {
                                emit layoutEdited(project);
                            }
                        });
    }
}

void ProjectView::submit(ProjectFileChange change) {
    // 一次一個寫入，永不解構（見 core/WorkerPools）/ One write at a time, never destroyed (see core/WorkerPools).
    static QThreadPool* const pool = createWorkerPool(1);
    auto* job = new QFutureWatcher<ProjectFileResult>(this);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    const auto stop = [cancel] { cancel->store(true); };
    connect(job, &QObject::destroyed, stop);
    connect(this, &ProjectView::leavingProject, job, [this, job, stop] {
        stop();
        job->disconnect(this);
    });
    BackgroundTasks::instance().watch(job, tr("Updating project files…"), stop);
    connect(job, &QFutureWatcherBase::finished, job, &QObject::deleteLater);
    connect(job, &QFutureWatcherBase::finished, this, [this, job, change] { onChanged(change, job->result()); });
    job->setFuture(QtConcurrent::run(pool, [project = project_, change, cancel] {
        return changeProjectFile(project, change, *cancel);
    }));
}

void ProjectView::onChanged(const ProjectFileChange& change, const ProjectFileResult& result) {
    if (result.outcome != Outcome::Applied) {
        switch (result.outcome) {
        case Outcome::UnsafePath:
            emit message(tr("Choose a name inside the selected folder. Links cannot be modified."));
            break;
        case Outcome::AlreadyExists:
            emit message(tr("%1 already exists.").arg(change.name));
            break;
        case Outcome::Changed:
            emit message(tr("The file changed on disk. Refresh the project and try again."));
            break;
        case Outcome::Failed:
            emit message(result.detail.isEmpty() ? tr("Could not update %1.").arg(QDir::toNativeSeparators(change.path))
                                                 : result.detail);
            break;
        default: break;
        }
        return;
    }
    switch (change.kind) {
    case Change::NewFile:
        emit reindexRequested();
        emit fileCreated(result.destination, change.content);
        emit fileActivated(result.destination);
        break;
    case Change::NewDirectory:
        selectPath(result.destination);
        break;
    case Change::Rename:
        emit pathRenamed(change.path, result.destination);
        selectPath(result.destination);
        break;
    case Change::Trash:
        emit pathDeleted(change.path);
        break;
    case Change::Ignore:
        emit reindexRequested();
        emit message(tr("Added %1 to .gitignore").arg(result.detail));
        break;
    }
}

}  // namespace je
