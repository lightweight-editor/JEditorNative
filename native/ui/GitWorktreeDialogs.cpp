#include "ui/GitWorktreeDialogs.h"

#include "core/GitRepository.h"
#include "core/GitWorker.h"
#include "core/LspTypes.h"
#include "core/PullRequests.h"
#include "ui/ItemViewKeys.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>

namespace je {

namespace {

constexpr int kWindowWidth = 760;
constexpr int kWindowHeight = 320;
constexpr int kAskWidth = 520;
constexpr int kShortCommit = 8;
constexpr int kPathRole = Qt::UserRole;

QTreeWidget* createList(QDialog* dialog, const QStringList& headers) {
    auto* list = new QTreeWidget(dialog);
    list->setHeaderLabels(headers);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    new ReturnActivatesItem(list);
    return list;
}

void layOut(QDialog* dialog, QTreeWidget* list, const QList<QPushButton*>& buttons, QWidget* footer = nullptr) {
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(scaled(kWindowWidth), scaled(kWindowHeight));
    auto* column = new QVBoxLayout;
    for (QPushButton* button : buttons) {
        button->setAutoDefault(false);
        column->addWidget(button);
    }
    column->addStretch(1);
    auto* body = new QHBoxLayout;
    body->addWidget(list, 1);
    body->addLayout(column);
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    auto* layout = new QVBoxLayout(dialog);
    layout->addLayout(body, 1);
    if (footer) {
        layout->addWidget(footer);
    }
    layout->addWidget(close);
}

QString stateText(const GitWorktree& worktree) {
    if (worktree.missing) {
        return GitWorktreesDialog::tr("Folder missing");
    }
    if (worktree.locked) {
        return worktree.lockReason.isEmpty() ? GitWorktreesDialog::tr("Locked") : GitWorktreesDialog::tr("Locked: %1").arg(worktree.lockReason);
    }
    return worktree.main ? GitWorktreesDialog::tr("Main") : QString();
}

QString stateText(const GitSubmodule& submodule) {
    QString text;
    switch (submodule.state) {
    case SubmoduleState::Current: text = GitSubmodulesDialog::tr("Up to date"); break;
    case SubmoduleState::Moved: text = GitSubmodulesDialog::tr("On another commit"); break;
    case SubmoduleState::NotCloned: text = GitSubmodulesDialog::tr("Not cloned"); break;
    case SubmoduleState::Conflicted: text = GitSubmodulesDialog::tr("Conflicted"); break;
    }
    return submodule.changed ? GitSubmodulesDialog::tr("%1, with uncommitted changes").arg(text) : text;
}

/// 新工作樹的輸入欄 / The fields for a new worktree.
class NewWorktreeDialog final : public QDialog {
public:
    NewWorktreeDialog(QWidget* parent, QString mainPath, QStringList branches, const QStringList& starts, const QString& current)
        : QDialog(parent), mainPath_(std::move(mainPath)), branches_(std::move(branches)), branch_(new QComboBox(this)),
          start_(new QComboBox(this)), path_(new QLineEdit(this)), open_(new QCheckBox(GitWorktreesDialog::tr("Open it when it is ready"), this)),
          buttons_(new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this)) {
        setObjectName(QStringLiteral("newWorktreeDialog"));
        setWindowTitle(GitWorktreesDialog::tr("New Worktree"));
        setMinimumWidth(scaled(kAskWidth));
        branch_->setObjectName(QStringLiteral("worktreeBranch"));
        start_->setObjectName(QStringLiteral("worktreeStart"));
        path_->setObjectName(QStringLiteral("worktreePath"));
        branch_->setEditable(true);
        branch_->addItems(branches_);
        branch_->setCurrentText({});
        start_->addItems(starts);
        start_->setCurrentText(current);
        open_->setChecked(true);
        auto* browse = new QPushButton(GitWorktreesDialog::tr("Browse…"), this);
        auto* folder = new QHBoxLayout;
        folder->addWidget(path_, 1);
        folder->addWidget(browse);
        auto* hint = new QLabel(GitWorktreesDialog::tr("Choose a branch that no worktree uses, or type a new name to create one."), this);
        hint->setWordWrap(true);
        auto* form = new QFormLayout(this);
        form->addRow(hint);
        form->addRow(GitWorktreesDialog::tr("Branch:"), branch_);
        form->addRow(GitWorktreesDialog::tr("Create it from:"), start_);
        form->addRow(GitWorktreesDialog::tr("Folder:"), folder);
        form->addRow(open_);
        form->addRow(buttons_);
        connect(branch_, &QComboBox::currentTextChanged, this, [this] {
            if (!edited_) {
                path_->setText(QDir::toNativeSeparators(suggestedWorktreePath(mainPath_, branch_->currentText().trimmed())));
            }
            validate();
        });
        connect(path_, &QLineEdit::textEdited, this, [this] { edited_ = true; });
        connect(path_, &QLineEdit::textChanged, this, [this] { validate(); });
        connect(browse, &QPushButton::clicked, this, [this] { this->browse(); });
        connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        validate();
    }

    NewWorktree value() const {
        const QString branch = branch_->currentText().trimmed();
        return {QDir::fromNativeSeparators(path_->text().trimmed()), branch, branches_.contains(branch) ? QString() : start_->currentText()};
    }
    bool openAfterwards() const { return open_->isChecked(); }

private:
    void browse() {
        const QString parent = QFileDialog::getExistingDirectory(this, GitWorktreesDialog::tr("Folder for the Worktree"),
                                                                 QFileInfo(mainPath_).absolutePath());
        if (!parent.isEmpty()) {
            edited_ = true;
            path_->setText(QDir::toNativeSeparators(QDir(parent).filePath(QFileInfo(value().path).fileName())));
        }
    }

    void validate() {
        const NewWorktree entered = value();
        start_->setEnabled(!branches_.contains(entered.branch));
        const QFileInfo target(entered.path);
        const bool free = !target.exists() || (target.isDir() && QDir(entered.path).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
        buttons_->button(QDialogButtonBox::Ok)->setEnabled(target.isAbsolute() && free && !addWorktreeArguments(entered).isEmpty());
    }

    QString mainPath_;
    QStringList branches_;
    QComboBox* branch_;
    QComboBox* start_;
    QLineEdit* path_;
    QCheckBox* open_;
    QDialogButtonBox* buttons_;
    bool edited_ = false;
};

}  // namespace

GitWorktreesDialog::GitWorktreesDialog(QWidget* parent, GitRepository* repository, OpenFolder open)
    : QDialog(parent), repository_(repository), open_(std::move(open)), list_(createList(this, {tr("Folder"), tr("Branch"), tr("Commit"), tr("Status")})),
      add_(new QPushButton(tr("New Worktree…"), this)), openButton_(new QPushButton(tr("Open"), this)),
      remove_(new QPushButton(tr("Remove…"), this)) {
    setObjectName(QStringLiteral("worktreesDialog"));
    setWindowTitle(tr("Worktrees"));
    layOut(this, list_, {add_, openButton_, remove_});
    connect(add_, &QPushButton::clicked, this, &GitWorktreesDialog::addWorktree);
    connect(openButton_, &QPushButton::clicked, this, &GitWorktreesDialog::openCurrent);
    connect(remove_, &QPushButton::clicked, this, &GitWorktreesDialog::removeCurrent);
    connect(list_, &QTreeWidget::itemActivated, this, &GitWorktreesDialog::openCurrent);
    connect(list_, &QTreeWidget::itemSelectionChanged, this, &GitWorktreesDialog::updateButtons);
    connect(repository_, &GitRepository::rootChanged, this, &QDialog::reject);
    updateButtons();
    refresh();
}

void GitWorktreesDialog::refresh() {
    repository_->run(worktreeListArguments(), GitRepository::Lane::Read, this,
                     [this](bool ok, const QByteArray& output, const QString&) { fill(ok ? parseWorktrees(output) : QList<GitWorktree>()); });
}

void GitWorktreesDialog::fill(const QList<GitWorktree>& worktrees) {
    worktrees_ = worktrees;
    list_->clear();
    for (const GitWorktree& worktree : worktrees) {
        const QString branch = worktree.branch.isEmpty() && !worktree.bare ? tr("detached") : worktree.branch;
        auto* item = new QTreeWidgetItem(list_, {QDir::toNativeSeparators(worktree.path), branch, worktree.head.left(kShortCommit), stateText(worktree)});
        if (pathKey(worktree.path) == pathKey(repository_->root())) {
            QFont bold = item->font(0);
            bold.setBold(true);
            item->setFont(0, bold);
        }
    }
    list_->setCurrentItem(list_->topLevelItem(0));
    updateButtons();
}

const GitWorktree* GitWorktreesDialog::current() const {
    const int row = list_->indexOfTopLevelItem(list_->currentItem());
    return row >= 0 && row < worktrees_.size() ? &worktrees_.at(row) : nullptr;
}

// 主要的工作樹、上鎖的與這個視窗正在用的都不能移除 / The main worktree, a locked one and the one this window uses stay.
void GitWorktreesDialog::updateButtons() {
    const GitWorktree* worktree = current();
    const bool here = worktree && pathKey(worktree->path) == pathKey(repository_->root());
    add_->setEnabled(!worktrees_.isEmpty());
    openButton_->setEnabled(worktree && !here && !worktree->missing && !worktree->bare);
    remove_->setEnabled(worktree && !here && !worktree->main && !worktree->locked);
}

void GitWorktreesDialog::openCurrent() {
    if (openButton_->isEnabled() && open_) {
        // 開到同一個視窗會關掉這個對話框，先複製路徑 / Opening in this window closes the dialog, so the path is copied first.
        const QString path = current()->path;
        open_(path);
    }
}

void GitWorktreesDialog::addWorktree() {
    repository_->run({QStringLiteral("branch"), QStringLiteral("-a"), QStringLiteral("--format=%(HEAD)%00%(refname)%00%(upstream:short)")},
                     GitRepository::Lane::Read, this, [this](bool ok, const QByteArray& output, const QString&) {
        QStringList used;
        for (const GitWorktree& worktree : std::as_const(worktrees_)) {
            used.append(worktree.branch);
        }
        QStringList available;
        QStringList starts;
        for (const GitBranch& branch : ok ? parseGitBranches(output) : QList<GitBranch>()) {
            starts.append(branch.name);
            if (!branch.remote && !used.contains(branch.name)) {
                available.append(branch.name);
            }
        }
        askNewWorktree(available, starts);
    });
}

void GitWorktreesDialog::askNewWorktree(const QStringList& branches, const QStringList& starts) {
    if (worktrees_.isEmpty()) {
        return;
    }
    NewWorktreeDialog dialog(this, worktrees_.first().path, branches, starts, repository_->status().branch);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const NewWorktree worktree = dialog.value();
    repository_->runCommand(tr("New Worktree"), addWorktreeArguments(worktree), {},
                            [guard = QPointer(this), path = worktree.path, open = dialog.openAfterwards()](bool ok) {
        if (!guard) {
            return;
        }
        guard->refresh();
        if (ok && open && guard->open_) {
            guard->open_(path);
        }
    });
}

// 先看裡面有沒有沒提交的東西，確認時才說得出會失去什麼 / Look for uncommitted work first, so the question can say what would be lost.
void GitWorktreesDialog::removeCurrent() {
    const GitWorktree* selected = current();
    if (!selected || !remove_->isEnabled()) {
        return;
    }
    const GitWorktree worktree = *selected;
    if (worktree.missing) {
        confirmRemoval(worktree, false);
        return;
    }
    repository_->run({QStringLiteral("-C"), worktree.path, QStringLiteral("status"), QStringLiteral("--porcelain")}, GitRepository::Lane::Read, this,
                     [this, worktree](bool ok, const QByteArray& output, const QString&) { confirmRemoval(worktree, !ok || !output.trimmed().isEmpty()); });
}

void GitWorktreesDialog::confirmRemoval(const GitWorktree& worktree, bool changed) {
    const QString folder = QDir::toNativeSeparators(worktree.path);
    const QString question = worktree.missing ? tr("Forget the worktrees whose folders are gone, including %1?").arg(folder)
                             : changed ? tr("%1 has changes that are not committed. Delete the folder and lose them?").arg(folder)
                                       : tr("Delete the folder %1? Its branch stays.").arg(folder);
    if (QMessageBox::question(this, tr("Remove Worktree"), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    repository_->runCommand(tr("Remove Worktree"), removeWorktreeArguments(worktree, changed), {}, [guard = QPointer(this)](bool) {
        if (guard) {
            guard->refresh();
        }
    });
}

GitSubmodulesDialog::GitSubmodulesDialog(QWidget* parent, GitRepository* repository, OpenFolder open)
    : QDialog(parent), repository_(repository), open_(std::move(open)), list_(createList(this, {tr("Folder"), tr("Commit"), tr("Status")})),
      status_(new QLabel(this)), update_(new QPushButton(tr("Update"), this)), updateAll_(new QPushButton(tr("Update All"), this)),
      openButton_(new QPushButton(tr("Open"), this)) {
    setObjectName(QStringLiteral("submodulesDialog"));
    setWindowTitle(tr("Submodules"));
    status_->setWordWrap(true);
    layOut(this, list_, {update_, updateAll_, openButton_}, status_);
    connect(update_, &QPushButton::clicked, this, [this] { update({currentPath()}); });
    connect(updateAll_, &QPushButton::clicked, this, [this] { update({}); });
    connect(openButton_, &QPushButton::clicked, this, &GitSubmodulesDialog::openCurrent);
    connect(list_, &QTreeWidget::itemActivated, this, &GitSubmodulesDialog::openCurrent);
    connect(list_, &QTreeWidget::itemSelectionChanged, this, &GitSubmodulesDialog::updateButtons);
    connect(repository_, &GitRepository::rootChanged, this, &QDialog::reject);
    updateButtons();
    refresh();
}

void GitSubmodulesDialog::refresh() {
    status_->setText(tr("Reading submodules…"));
    struct Read {
        QList<GitSubmodule> submodules;
        QString error;
    };
    auto read = std::make_shared<Read>();
    repository_->runTask(GitRepository::Lane::Read, this, [read](const GitContext& git) {
        const GitOutput output = runGitWorker(git, submoduleListArguments());
        read->error = output.ok ? QString() : output.error.trimmed();
        read->submodules = output.ok ? parseSubmodules(output.data) : QList<GitSubmodule>();
        for (GitSubmodule& submodule : read->submodules) {
            if (submodule.state != SubmoduleState::NotCloned && !git.cancelled->load()) {
                const QString folder = QDir(git.root).filePath(submodule.path);
                submodule.changed = !runGitWorker(git, {QStringLiteral("-C"), folder, QStringLiteral("status"), QStringLiteral("--porcelain")}).data.trimmed().isEmpty();
            }
        }
    }, [this, read] {
        fill(read->submodules);
        status_->setText(!read->error.isEmpty() ? read->error
                         : read->submodules.isEmpty() ? tr("This repository has no submodules.")
                                                      : tr("Update checks out the commit recorded here and clones what is missing."));
    });
}

void GitSubmodulesDialog::fill(const QList<GitSubmodule>& submodules) {
    const QString selected = currentPath();
    list_->clear();
    for (const GitSubmodule& submodule : submodules) {
        const QString commit = submodule.commit.left(kShortCommit) + (submodule.description.isEmpty() ? QString() : u' ' + submodule.description);
        auto* item = new QTreeWidgetItem(list_, {submodule.path, commit, stateText(submodule)});
        item->setData(0, kPathRole, submodule.path);
        // 還沒複製的沒有內容可開 / One that is not cloned has nothing to open.
        item->setData(1, kPathRole, submodule.state != SubmoduleState::NotCloned);
        if (submodule.path == selected || !list_->currentItem()) {
            list_->setCurrentItem(item);
        }
    }
    updateButtons();
}

QString GitSubmodulesDialog::currentPath() const {
    return list_->currentItem() ? list_->currentItem()->data(0, kPathRole).toString() : QString();
}

void GitSubmodulesDialog::updateButtons() {
    const bool selected = !currentPath().isEmpty();
    update_->setEnabled(selected && !busy_);
    updateAll_->setEnabled(list_->topLevelItemCount() > 0 && !busy_);
    openButton_->setEnabled(selected && list_->currentItem()->data(1, kPathRole).toBool());
}

void GitSubmodulesDialog::openCurrent() {
    if (openButton_->isEnabled() && open_) {
        const QString path = repository_->absolutePath(currentPath());
        open_(path);
    }
}

// 裡面有會被蓋掉的修改時 git 自己會拒絕，不加 --force / Git itself refuses when local changes would be overwritten; --force
// is never added.
void GitSubmodulesDialog::update(const QStringList& paths) {
    busy_ = true;
    updateButtons();
    status_->setText(tr("Updating submodules…"));
    repository_->runCommand(tr("Update Submodules"), updateSubmodulesArguments(paths), {}, [guard = QPointer(this)](bool) {
        if (guard) {
            guard->busy_ = false;
            guard->refresh();
        }
    });
}

}  // namespace je
