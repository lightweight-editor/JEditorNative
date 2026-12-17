#include "ui/CommitPanel.h"

#include "core/GitRepository.h"
#include "core/Settings.h"
#include "ui/Theme.h"

#include <QCheckBox>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr char kMessageHistoryKey[] = "git/commitMessages";
constexpr int kMessageHistoryLimit = 20;
constexpr int kMessageMenuWidth = 80;

constexpr int kEntryRole = Qt::UserRole + 1;
constexpr int kNameColumn = 0;
constexpr int kDirectoryColumn = 1;
constexpr int kMessageStretch = 1;
constexpr int kTreeStretch = 3;
// PyCharm 用來標示未納入版本控制檔案的紅棕色 / The red-brown PyCharm uses for unversioned files.
const QColor kUnversionedColor(0xd1, 0x67, 0x5a);

QByteArray nulJoined(const QStringList& paths) {
    QByteArray bytes;
    for (const QString& path : paths) {
        bytes.append(path.toUtf8()).append('\0');
    }
    return bytes;
}

QStringList pathsOf(const QList<GitFileStatus>& files) {
    QStringList paths;
    for (const GitFileStatus& file : files) {
        if (!file.originalPath.isEmpty()) {
            paths.append(file.originalPath);
        }
        paths.append(file.path);
    }
    return paths;
}

QColor colourFor(const GitFileStatus& file) {
    const Theme& theme = currentTheme();
    if (file.conflicted) {
        return theme.errorUnderline;
    }
    if (file.untracked) {
        return kUnversionedColor;
    }
    if (file.isAdded()) {
        return theme.vcsAdded.lighter();
    }
    if (file.index == 'D' || file.worktree == 'D') {
        return theme.mutedForeground;
    }
    return theme.infoUnderline;
}

// 進行中的操作對應的 git 子命令 / The git subcommand of an operation in progress.
QString operationCommand(GitOperation operation) {
    switch (operation) {
    case GitOperation::Rebase:
        return QStringLiteral("rebase");
    case GitOperation::Merge:
        return QStringLiteral("merge");
    case GitOperation::CherryPick:
        return QStringLiteral("cherry-pick");
    case GitOperation::Revert:
        return QStringLiteral("revert");
    case GitOperation::None:
        break;
    }
    return {};
}

}  // namespace

CommitPanel::CommitPanel(GitRepository* repository, QWidget* parent) : QWidget(parent), repository_(repository) {
    buildUi();
    connect(repository_, &GitRepository::statusChanged, this, &CommitPanel::rebuild);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &CommitPanel::rebuild);
    rebuild();
}

void CommitPanel::buildUi() {
    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(2);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->header()->setStretchLastSection(true);
    tree_->header()->setSectionResizeMode(kNameColumn, QHeaderView::ResizeToContents);
    connect(tree_, &QTreeWidget::itemChanged, this, &CommitPanel::onItemChanged);
    connect(tree_, &QTreeWidget::itemActivated, this, &CommitPanel::onActivated);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &CommitPanel::showContextMenu);

    message_ = new QPlainTextEdit(this);
    message_->setPlaceholderText(tr("Commit Message"));
    // PyCharm：Ctrl+M 列出之前的提交訊息 / PyCharm: Ctrl+M lists earlier commit messages.
    auto* historyShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_M), message_);
    historyShortcut->setContext(Qt::WidgetShortcut);
    connect(historyShortcut, &QShortcut::activated, this, &CommitPanel::showMessageHistory);
    auto* amendShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_M), this);
    amendShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(amendShortcut, &QShortcut::activated, this, &CommitPanel::toggleAmend);
    auto* commitShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), message_);
    commitShortcut->setContext(Qt::WidgetShortcut);
    connect(commitShortcut, &QShortcut::activated, this, [this] { commit(false); });

    auto* splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(tree_);
    splitter->addWidget(message_);
    splitter->setStretchFactor(0, kTreeStretch);
    splitter->setStretchFactor(1, kMessageStretch);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(buildOperationBar());
    layout->addWidget(splitter, 1);
    layout->addWidget(buildCommitRow());
}

QWidget* CommitPanel::buildOperationBar() {
    operationBar_ = new QWidget(this);
    operationLabel_ = new QLabel(operationBar_);
    operationLabel_->setWordWrap(true);
    auto* continueButton = new QPushButton(tr("Continue"), operationBar_);
    auto* abortButton = new QPushButton(tr("Abort"), operationBar_);
    connect(continueButton, &QPushButton::clicked, this, [this] { finishOperation(false); });
    connect(abortButton, &QPushButton::clicked, this, [this] { finishOperation(true); });
    auto* layout = new QHBoxLayout(operationBar_);
    layout->addWidget(operationLabel_, 1);
    layout->addWidget(continueButton);
    layout->addWidget(abortButton);
    operationBar_->hide();
    return operationBar_;
}

QWidget* CommitPanel::buildCommitRow() {
    auto* row = new QWidget(this);
    amend_ = new QCheckBox(tr("Amend"), row);
    commitButton_ = new QPushButton(tr("Commit"), row);
    commitPushButton_ = new QPushButton(tr("Commit and Push…"), row);
    commitButton_->setDefault(true);
    connect(commitButton_, &QPushButton::clicked, this, [this] { commit(false); });
    connect(commitPushButton_, &QPushButton::clicked, this, [this] { commit(true); });
    auto* refresh = new QToolButton(row);
    refresh->setText(tr("Refresh"));
    connect(refresh, &QToolButton::clicked, repository_, &GitRepository::scheduleRefresh);
    auto* layout = new QHBoxLayout(row);
    layout->addWidget(amend_);
    layout->addWidget(refresh);
    layout->addStretch(1);
    layout->addWidget(commitButton_);
    layout->addWidget(commitPushButton_);
    return row;
}

void CommitPanel::focusMessage() {
    repository_->scheduleRefresh();
    message_->setFocus();
}

void CommitPanel::rebuild() {
    rebuilding_ = true;
    tree_->clear();
    files_ = repository_->status().files;
    QList<int> changes;
    QList<int> unversioned;
    QList<int> conflicts;
    for (int i = 0; i < files_.size(); ++i) {
        const GitFileStatus& file = files_[i];
        (file.conflicted ? conflicts : file.untracked ? unversioned : changes).append(i);
    }
    for (const auto& [group, files] : {std::pair{Group::Conflicts, &conflicts}, std::pair{Group::Changes, &changes},
                                       std::pair{Group::Unversioned, &unversioned}}) {
        if (!files->isEmpty()) {
            addGroup(group, *files)->setExpanded(true);
        }
    }
    rebuilding_ = false;
    updateOperationBar();
    const bool valid = repository_->isValid();
    commitButton_->setEnabled(valid);
    commitPushButton_->setEnabled(valid);
}

QTreeWidgetItem* CommitPanel::addGroup(Group group, const QList<int>& indexes) {
    const QString title = group == Group::Changes       ? tr("Changes")
                          : group == Group::Unversioned ? tr("Unversioned Files")
                                                        : tr("Conflicts");
    auto* header = new QTreeWidgetItem(tree_, {title, tr("%n file(s)", nullptr, static_cast<int>(indexes.size()))});
    header->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
    // 預設只勾選已追蹤的變更，和 PyCharm 一樣 / Only tracked changes are ticked by default, as in PyCharm.
    const bool defaultChecked = group == Group::Changes;
    for (const int index : indexes) {
        const GitFileStatus& file = files_[index];
        const QFileInfo info(file.path.endsWith(u'/') ? file.path.chopped(1) : file.path);
        auto* item = new QTreeWidgetItem(header, {info.fileName(), info.path() == QStringLiteral(".") ? QString() : info.path()});
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setData(kNameColumn, kEntryRole, index);
        item->setForeground(kNameColumn, colourFor(file));
        item->setForeground(kDirectoryColumn, currentTheme().mutedForeground);
        item->setToolTip(kNameColumn, file.originalPath.isEmpty() ? file.path : file.originalPath + QStringLiteral(" → ") + file.path);
        item->setCheckState(kNameColumn, userChecks_.value(file.path, defaultChecked) ? Qt::Checked : Qt::Unchecked);
    }
    return header;
}

void CommitPanel::updateOperationBar() {
    const QString command = operationCommand(repository_->operation());
    operationBar_->setVisible(!command.isEmpty());
    if (!command.isEmpty()) {
        operationLabel_->setText(tr("A %1 is in progress. Resolve the conflicts, add the files, then continue.").arg(command));
    }
}

void CommitPanel::onItemChanged(QTreeWidgetItem* item) {
    const QVariant entry = item->data(kNameColumn, kEntryRole);
    if (rebuilding_ || !entry.isValid()) {
        return;
    }
    userChecks_.insert(files_.value(entry.toInt()).path, item->checkState(kNameColumn) == Qt::Checked);
}

void CommitPanel::onActivated(QTreeWidgetItem* item) {
    const QVariant entry = item->data(kNameColumn, kEntryRole);
    if (!entry.isValid()) {
        return;
    }
    const GitFileStatus file = files_.value(entry.toInt());
    const QString path = repository_->absolutePath(file.path);
    // 未納入版本控制的檔案沒有差異可看，直接開檔 / An unversioned file has no diff, so it is opened.
    if (file.untracked) {
        emit openFileRequested(path);
    } else {
        emit diffRequested(path);
    }
}

QList<GitFileStatus> CommitPanel::entries(bool checkedOnly) const {
    QList<GitFileStatus> result;
    for (int group = 0; group < tree_->topLevelItemCount(); ++group) {
        const QTreeWidgetItem* header = tree_->topLevelItem(group);
        for (int child = 0; child < header->childCount(); ++child) {
            const QTreeWidgetItem* item = header->child(child);
            if (!checkedOnly || item->checkState(kNameColumn) == Qt::Checked) {
                result.append(files_.value(item->data(kNameColumn, kEntryRole).toInt()));
            }
        }
    }
    return result;
}

QList<GitFileStatus> CommitPanel::selectedEntries() const {
    QList<GitFileStatus> result;
    for (const QTreeWidgetItem* item : tree_->selectedItems()) {
        const QVariant entry = item->data(kNameColumn, kEntryRole);
        if (entry.isValid()) {
            result.append(files_.value(entry.toInt()));
        }
    }
    return result;
}

void CommitPanel::showContextMenu(const QPoint& position) {
    const QList<GitFileStatus> selected = selectedEntries();
    if (selected.isEmpty()) {
        return;
    }
    QMenu menu(this);
    menu.addAction(tr("Show Diff"), this, [this] { onActivated(tree_->currentItem()); });
    menu.addAction(tr("Jump to Source"), this, [this, selected] {
        emit openFileRequested(repository_->absolutePath(selected.first().path));
    });
    menu.addSeparator();
    menu.addAction(tr("Rollback…"), this, [this, selected] { rollback(selected); });
    menu.addAction(tr("Add to VCS"), this, [this, selected] { addToVcs(selected); });
    menu.addAction(tr("Add to .gitignore"), this, [this, selected] { addToGitignore(selected); });
    menu.exec(tree_->viewport()->mapToGlobal(position));
}

void CommitPanel::commit(bool push) {
    if (!repository_->prepareWrite(this, saveAll_, [this, push] { commit(push); })) {
        return;
    }
    const QString text = message_->toPlainText().trimmed();
    if (text.isEmpty()) {
        emit message(tr("Enter a commit message"));
        message_->setFocus();
        return;
    }
    const QStringList paths = pathsOf(entries(true));
    if (paths.isEmpty() && !amend_->isChecked()) {
        emit message(tr("Select the files to commit"));
        return;
    }
    if (paths.isEmpty()) {
        runCommit({}, text, push);
        return;
    }
    repository_->runCommand(tr("Add"), {QStringLiteral("add"), QStringLiteral("-A"), QStringLiteral("--pathspec-from-file=-"),
                                        QStringLiteral("--pathspec-file-nul")},
                            nulJoined(paths), [this, paths, text, push](bool ok) {
                                if (ok) {
                                    runCommit(paths, text, push);
                                }
                            });
}

void CommitPanel::runCommit(const QStringList& paths, const QString& text, bool push) {
    QStringList arguments{QStringLiteral("commit"), QStringLiteral("-m"), text};
    if (amend_->isChecked()) {
        arguments.append(QStringLiteral("--amend"));
    }
    // 合併或變基進行中，git 不允許只提交部分檔案；這時提交整個索引
    // Git refuses a partial commit during a merge or rebase, so the whole index is committed then.
    QByteArray stdinData;
    if (!paths.isEmpty() && repository_->operation() == GitOperation::None) {
        arguments.append({QStringLiteral("--pathspec-from-file=-"), QStringLiteral("--pathspec-file-nul")});
        stdinData = nulJoined(paths);
    }
    repository_->runCommand(tr("Commit"), arguments, stdinData, [this, push](bool ok) {
        if (!ok) {
            emit message(tr("Commit failed; see the Log panel"));
            return;
        }
        rememberMessage(message_->toPlainText().trimmed());
        message_->clear();
        amend_->setChecked(false);
        userChecks_.clear();
        emit message(tr("Committed"));
        if (push) {
            emit pushRequested();
        }
    });
}

void CommitPanel::rememberMessage(const QString& text) {
    if (text.isEmpty()) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(QLatin1StringView(kMessageHistoryKey),
                       pushRecent(settings->value(QLatin1StringView(kMessageHistoryKey)).toStringList(), text, kMessageHistoryLimit));
}

void CommitPanel::showMessageHistory() {
    const QStringList history = openSettings()->value(QLatin1StringView(kMessageHistoryKey)).toStringList();
    if (history.isEmpty()) {
        emit message(tr("No earlier commit messages"));
        return;
    }
    QMenu menu(this);
    for (const QString& text : history) {
        QString title = text.section(u'\n', 0, 0);
        if (title.size() > kMessageMenuWidth) {
            title = title.left(kMessageMenuWidth) + QStringLiteral("…");
        }
        menu.addAction(title, this, [this, text] { message_->setPlainText(text); });
    }
    menu.exec(message_->mapToGlobal(message_->cursorRect().bottomLeft()));
}

void CommitPanel::toggleAmend() {
    amend_->setChecked(!amend_->isChecked());
}

void CommitPanel::rollback(const QList<GitFileStatus>& files) {
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Rollback"),
        tr("Roll back the changes in %n file(s)? Local changes are lost; unversioned files go to the recycle bin.", nullptr,
           static_cast<int>(files.size())));
    if (answer != QMessageBox::Yes) {
        return;
    }
    QList<GitFileStatus> restore;
    QList<GitFileStatus> unstage;
    QStringList failed;
    for (const GitFileStatus& file : files) {
        if (file.untracked) {
            if (!QFile::moveToTrash(repository_->absolutePath(file.path))) {
                failed.append(file.path);
            }
        } else {
            // 新加入的檔案只退出索引，檔案本身留著 / A newly added file only leaves the index; the file stays.
            (file.isAdded() ? unstage : restore).append(file);
        }
    }
    const QStringList pathspec{QStringLiteral("--pathspec-from-file=-"), QStringLiteral("--pathspec-file-nul")};
    if (!restore.isEmpty()) {
        repository_->runCommand(tr("Rollback"),
                                QStringList{QStringLiteral("restore"), QStringLiteral("--source=HEAD"), QStringLiteral("--staged"),
                                            QStringLiteral("--worktree")} + pathspec,
                                nulJoined(pathsOf(restore)));
    }
    if (!unstage.isEmpty()) {
        repository_->runCommand(tr("Rollback"), QStringList{QStringLiteral("restore"), QStringLiteral("--staged")} + pathspec,
                                nulJoined(pathsOf(unstage)));
    }
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, tr("Rollback"), tr("Could not move to the recycle bin:\n%1").arg(failed.join(u'\n')));
    }
    repository_->scheduleRefresh();
}

void CommitPanel::addToVcs(const QList<GitFileStatus>& files) {
    repository_->runCommand(tr("Add to VCS"), {QStringLiteral("add"), QStringLiteral("--pathspec-from-file=-"),
                                               QStringLiteral("--pathspec-file-nul")},
                            nulJoined(pathsOf(files)));
}

void CommitPanel::addToGitignore(const QList<GitFileStatus>& files) {
    const QString path = repository_->absolutePath(QStringLiteral(".gitignore"));
    QFile existing(path);
    QByteArray content = existing.open(QIODevice::ReadOnly) ? existing.readAll() : QByteArray();
    existing.close();
    if (!content.isEmpty() && !content.endsWith('\n')) {
        content.append('\n');
    }
    // 前面加 / 只比對倉庫根目錄下的這個路徑，不會誤中別處同名的檔案
    // A leading / anchors the pattern at the repository root, so same-named files elsewhere are not hit.
    for (const GitFileStatus& file : files) {
        content.append('/').append(file.path.toUtf8()).append('\n');
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
        QMessageBox::warning(this, tr("Add to .gitignore"), tr("Could not write %1: %2").arg(path, file.errorString()));
        return;
    }
    repository_->scheduleRefresh();
}

void CommitPanel::finishOperation(bool abort) {
    const QString command = operationCommand(repository_->operation());
    if (command.isEmpty()) {
        return;
    }
    if (abort && QMessageBox::question(this, tr("Abort"), tr("Abort the %1 and return to where it started?").arg(command))
                     != QMessageBox::Yes) {
        return;
    }
    repository_->runCommand(abort ? tr("Abort") : tr("Continue"),
                            {command, abort ? QStringLiteral("--abort") : QStringLiteral("--continue")});
}

}  // namespace je
