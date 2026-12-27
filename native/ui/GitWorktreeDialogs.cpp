#include "ui/GitWorktreeDialogs.h"

#include "core/GitRepository.h"
#include "core/GitWorker.h"
#include "core/LspTypes.h"
#include "core/BackgroundTasks.h"
#include "core/PullRequests.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "core/WorktreeFiles.h"
#include "ui/AgentLaunchForm.h"
#include "ui/AgentMonitor.h"
#include "ui/ItemViewKeys.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"
#include "ui/WorktreeCleanupDialog.h"
#include "ui/WorktreeComparisonDialog.h"
#include "ui/WorktreePairs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDeadlineTimer>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

#include <memory>

namespace je {

namespace {

constexpr int kWindowWidth = 760;
constexpr int kOverviewWidth = 1200;
constexpr int kProgressWidth = 240;
constexpr int kWindowHeight = 320;
constexpr int kAskWidth = 520;
constexpr int kShortCommit = 8;
constexpr int kPathRole = Qt::UserRole;
constexpr int kShownFiles = 200;
constexpr int kFileRows = 4;
enum WorktreeColumn { FolderColumn, BranchColumn, AgentColumn, ProgressColumn, ReviewColumn, ChangedColumn, TestsColumn, RequestColumn, StatusColumn };
// 看著清單時也不能一直佔用 CPU：至少隔十秒，而且讀取的時間不超過二十分之一
// Watching the list must not keep the CPU busy: at least ten seconds apart, and reading takes no more than a twentieth of the time.
constexpr qint64 kMinimumGapMs = 10000;
constexpr qint64 kCostShare = 20;
constexpr qint64 kRequestsGapMs = 120000;

QThreadPool* overviewPool() {
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority);
    return pool;
}

QThreadPool* requestsPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

QThreadPool* filesPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

QString testsText(const WorktreeState& state) {
    if (!state.tests) {
        return GitWorktreesDialog::tr("Not run");
    }
    const QString result = state.tests->failed > 0 ? GitWorktreesDialog::tr("%1 failed, %2 passed").arg(state.tests->failed).arg(state.tests->passed)
                                                   : GitWorktreesDialog::tr("%1 passed").arg(state.tests->passed);
    return state.testsAreOld() ? GitWorktreesDialog::tr("%1, before the last change").arg(result) : result;
}

QTreeWidget* createList(QDialog* dialog, const QStringList& headers) {
    auto* list = new QTreeWidget(dialog);
    list->setHeaderLabels(headers);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    // 同一個倉庫的資料夾前面都一樣，看得出差別的是最後一段 / Folders of one repository start the same; the end tells them apart.
    list->setTextElideMode(Qt::ElideLeft);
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

/// .worktreeinclude 指名、新工作樹也要有的檔案；建立之前就列出來 / The files that .worktreeinclude names for the new worktree, listed before it is made.
class WorktreeFilesBox final : public QWidget {
public:
    WorktreeFilesBox(const QString& mainPath, QWidget* parent)
        : QWidget(parent), copy_(new QCheckBox(GitWorktreesDialog::tr("Reading %1…").arg(QLatin1StringView(kWorktreeIncludeFile)), this)), list_(new QListWidget(this)),
          cancelled_(std::make_shared<std::atomic_bool>(false)) {
        copy_->setObjectName(QStringLiteral("copyWorktreeFiles"));
        list_->setObjectName(QStringLiteral("worktreeFiles"));
        list_->setSelectionMode(QAbstractItemView::NoSelection);
        list_->hide();
        copy_->setChecked(true);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(copy_);
        layout->addWidget(list_);
        if (!QFileInfo::exists(QDir(mainPath).filePath(QLatin1StringView(kWorktreeIncludeFile)))) {
            hide();
            return;
        }
        auto* watcher = new QFutureWatcher<WorktreeFiles>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] { show(watcher->result()); });
        GitContext git = checkpointContext(mainPath);
        git.cancelled = cancelled_;
        watcher->setFuture(QtConcurrent::run(filesPool(), &filesForNewWorktree, git));
    }
    ~WorktreeFilesBox() override { cancelled_->store(true); }

    /// 還沒讀完時回傳空的，因為使用者還沒看過會複製什麼 / Nothing until they are read, since the user has not seen what would be copied.
    QStringList files() const { return copy_->isChecked() ? files_ : QStringList(); }

private:
    using QWidget::show;
    void show(const WorktreeFiles& files) {
        files_ = files.paths;
        const int count = static_cast<int>(files_.size());
        copy_->setText(!files.error.isEmpty() ? GitWorktreesDialog::tr("Could not read the ignored files: %1").arg(files.error.section(u'\n', 0, 0))
                       : count == 0 ? GitWorktreesDialog::tr("%1 matches no ignored file").arg(QLatin1StringView(kWorktreeIncludeFile))
                                    : GitWorktreesDialog::tr("Also copy %n ignored file(s), %1", nullptr, count).arg(QLocale().formattedDataSize(files.bytes)));
        copy_->setToolTip(GitWorktreesDialog::tr("Named by %1 in the main worktree").arg(QLatin1StringView(kWorktreeIncludeFile)));
        copy_->setEnabled(count > 0);
        for (const QString& path : files_.first(std::min<qsizetype>(count, kShownFiles))) {
            list_->addItem(QDir::toNativeSeparators(path));
        }
        if (count > kShownFiles) {
            list_->addItem(GitWorktreesDialog::tr("… and %1 more").arg(count - kShownFiles));
        }
        list_->setFixedHeight(std::clamp(list_->count(), 1, kFileRows) * list_->sizeHintForRow(0) + 2 * list_->frameWidth());
        list_->setVisible(count > 0);
    }

    QCheckBox* copy_;
    QListWidget* list_;
    QStringList files_;
    std::shared_ptr<std::atomic_bool> cancelled_;
};

/// 在背景複製，完成後才繼續，代理一開始就有這些檔案 / Copies in the background and goes on afterwards, so the agent has the files from the start.
void copyIntoWorktree(GitRepository* repository, const QString& from, const QString& to, const QStringList& files, const std::function<void()>& then) {
    if (files.isEmpty()) {
        then();
        return;
    }
    auto* watcher = new QFutureWatcher<CopiedFiles>(repository);
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    const QString title = GitWorktreesDialog::tr("Copy Ignored Files");
    QObject::connect(watcher, &QFutureWatcherBase::finished, repository, [watcher, repository, title, then] {
        const QStringList failed = watcher->result().failed;
        watcher->deleteLater();
        if (!failed.isEmpty()) {
            emit repository->commandFinished(false, title, GitWorktreesDialog::tr("These files were not copied:\n%1").arg(failed.first(std::min<qsizetype>(failed.size(), kShownFiles)).join(u'\n')));
        }
        then();
    });
    BackgroundTasks::instance().watch(watcher, title, [cancelled] { cancelled->store(true); });
    watcher->setFuture(QtConcurrent::run(filesPool(), [from, to, files, cancelled] { return copyWorktreeFiles(from, to, files, *cancelled); }));
}

/// 新工作樹的輸入欄 / The fields for a new worktree.
class NewWorktreeDialog final : public QDialog {
public:
    NewWorktreeDialog(QWidget* parent, QString mainPath, QStringList branches, const QStringList& starts, const QString& current)
        : QDialog(parent), mainPath_(std::move(mainPath)), branches_(std::move(branches)), branch_(new QComboBox(this)),
          start_(new QComboBox(this)), path_(new QLineEdit(this)), open_(new QCheckBox(GitWorktreesDialog::tr("Open it when it is ready"), this)),
          files_(new WorktreeFilesBox(mainPath_, this)), agent_(new AgentLaunchForm(AgentLaunchForm::Purpose::NewWorktree, mainPath_, this)),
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
        form->addRow(files_);
        form->addRow(open_);
        form->addRow(agent_);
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
        connect(open_, &QCheckBox::toggled, agent_, &QWidget::setEnabled);
        connect(open_, &QCheckBox::toggled, this, [this] { validate(); });
        connect(agent_, &AgentLaunchForm::changed, this, [this] { validate(); });
        connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
            agent_->remember();
            accept();
        });
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        validate();
    }

    NewWorktree value() const {
        const QString branch = branch_->currentText().trimmed();
        return {QDir::fromNativeSeparators(path_->text().trimmed()), branch, branches_.contains(branch) ? QString() : start_->currentText()};
    }
    QStringList files() const { return files_->files(); }
    bool openAfterwards() const { return open_->isChecked(); }
    AgentRequest agent() const { return agent_->value(); }
    void fillIn(const WorktreeStart& start) {
        branch_->setCurrentText(start.branch);
        agent_->setPrompt(start.prompt);
    }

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
        buttons_->button(QDialogButtonBox::Ok)->setEnabled(target.isAbsolute() && free && !addWorktreeArguments(entered).isEmpty()
                                                               && (!open_->isChecked() || agent_->isValid()));
    }

    QString mainPath_;
    QStringList branches_;
    QComboBox* branch_;
    QComboBox* start_;
    QLineEdit* path_;
    QCheckBox* open_;
    WorktreeFilesBox* files_;
    AgentLaunchForm* agent_;
    QDialogButtonBox* buttons_;
    bool edited_ = false;
};

}  // namespace

GitWorktreesDialog::GitWorktreesDialog(QWidget* parent, GitRepository* repository, Hooks hooks)
    : QDialog(parent), repository_(repository), hooks_(std::move(hooks)), cancelled_(std::make_shared<std::atomic_bool>(false)), timer_(new QTimer(this)),
      list_(createList(this, {tr("Folder"), tr("Branch"), tr("Agent"), tr("Progress"), tr("Unseen changes"), tr("Last change"), tr("Tests"), tr("Pull request"), tr("Status")})),
      review_(new QPushButton(tr("Review"), this)), compare_(new QPushButton(tr("Compare…"), this)), start_(new QPushButton(tr("Start Agent…"), this)),
      add_(new QPushButton(tr("New Worktree…"), this)), fromIssue_(new QPushButton(tr("From Issue…"), this)), openButton_(new QPushButton(tr("Open"), this)),
      remove_(new QPushButton(tr("Remove…"), this)), cleanUp_(new QPushButton(tr("Clean Up…"), this)) {
    setObjectName(QStringLiteral("worktreesDialog"));
    setWindowTitle(tr("Worktrees"));
    pairs_ = new QPushButton(tr("Compare Pairs…"), this);
    selection_ = new QLabel(this);
    selection_->setWordWrap(true);
    selection_->setTextFormat(Qt::PlainText);
    layOut(this, list_, {review_, compare_, pairs_, start_, openButton_, add_, fromIssue_, remove_, cleanUp_}, selection_);
    updatePairs();
    resize(scaled(kOverviewWidth), scaled(kWindowHeight));
    // 看得出是哪一家、也裝了它的用戶端才有 / Only with a known service whose client is installed.
    list_->hideColumn(RequestColumn);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &GitWorktreesDialog::refresh);
    if (hooks_.agents != nullptr) {
        connect(hooks_.agents, &AgentMonitor::changed, this, &GitWorktreesDialog::showAgents);
    } else {
        list_->hideColumn(AgentColumn);
    }
    connect(review_, &QPushButton::clicked, this, &GitWorktreesDialog::reviewCurrent);
    connect(compare_, &QPushButton::clicked, this, [this] {
        if (const auto* first = current()) {
            compare(this, *first);
        }
    });
    connect(pairs_, &QPushButton::clicked, this, [this] {
        auto* matrix = new WorktreePairs(this, markedTrees(), hooks_.checkpointsFolder,
                                        [this](QWidget* owner, const WorktreeComparison& sample) {
                                            compare(owner, sample.left.source, &sample);
                                        });
        matrix->show();
    });
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem*, int column) {
        if (column == FolderColumn) {
            updatePairs();
        }
    });
    connect(start_, &QPushButton::clicked, this, [this] { startAgent(); });
    start_->setVisible(hooks_.launch != nullptr);
    connect(add_, &QPushButton::clicked, this, [this] { addWorktree(); });
    connect(fromIssue_, &QPushButton::clicked, this, [this] { hooks_.chooseIssue(); });
    fromIssue_->setVisible(hooks_.chooseIssue != nullptr);
    fromIssue_->setToolTip(tr("Create a worktree for an open issue and start an agent on it"));
    connect(openButton_, &QPushButton::clicked, this, &GitWorktreesDialog::openCurrent);
    connect(remove_, &QPushButton::clicked, this, &GitWorktreesDialog::removeCurrent);
    connect(cleanUp_, &QPushButton::clicked, this, &GitWorktreesDialog::cleanUp);
    connect(list_, &QTreeWidget::itemActivated, this, &GitWorktreesDialog::reviewCurrent);
    connect(list_, &QTreeWidget::itemSelectionChanged, this, &GitWorktreesDialog::updateButtons);
    connect(repository_, &GitRepository::rootChanged, this, &QDialog::reject);
    updateButtons();
    refresh();
}

void GitWorktreesDialog::done(int result) {
    if (IntegrationDraftDialog::closeUnder(this)) {
        QDialog::done(result);
    }
}

GitWorktreesDialog::~GitWorktreesDialog() {
    cancelled_->store(true);
}

QList<GitWorktree> GitWorktreesDialog::markedTrees() const {
    QList<GitWorktree> marked;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        if (list_->topLevelItem(i)->checkState(FolderColumn) == Qt::Checked) {
            marked.append(worktrees_.at(i));
        }
    }
    return marked;
}

void GitWorktreesDialog::updatePairs() {
    const auto marked = markedTrees();
    const auto count = marked.size();
    QStringList missing;
    for (const auto& tree : marked) {
        if (tree.missing) {
            missing.append(tree.path);
        }
    }
    pairs_->setEnabled(count >= WorktreePairs::kMinimum && count <= WorktreePairs::kMaximum && !hooks_.checkpointsFolder.isEmpty());
    QString text = tr("Check 3 to 6 folders to compare pairs. Selected %1 · Pairs %2").arg(count).arg(count * (count - 1) / 2);
    if (!missing.isEmpty()) {
        text += u'\n' + tr("Missing folders: %1").arg(missing.join(QStringLiteral(", ")));
    }
    selection_->setText(text);
}

void GitWorktreesDialog::compare(QWidget* parent, const GitWorktree& first, const WorktreeComparison* sampled) {
    auto trees = worktrees_;
    if (sampled) {
        trees.removeIf([sampled](const GitWorktree& tree) { return tree.path == sampled->right.source.path; });
        trees.append(sampled->right.source);
    }
    WorktreeIntegrationDialog::Publish publish;
    if (hooks_.integration) {
        publish = [this](const IntegrationReport& report) {
            const auto integration = hooks_.integration;
            const QPointer<GitWorktreesDialog> guard(this);
            accept();
            if (guard && result() == QDialog::Accepted) {
                integration(report);
            }
        };
    }
    auto* dialog = new WorktreeComparisonDialog(parent, first, trees, hooks_.checkpointsFolder, bool(hooks_.coordinate),
                                                sampled, repository_->root(), std::move(publish), hooks_.draft);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const auto draft = dialog->coordination();
        const auto coordinate = hooks_.coordinate;
        if (coordinate && !draft.items.isEmpty()) {
            const QPointer<GitWorktreesDialog> guard(this);
            accept();
            if (guard && result() == QDialog::Accepted) {
                coordinate(draft);
            }
        }
    }, Qt::SingleShotConnection);
    dialog->show();
}

void GitWorktreesDialog::refresh() {
    // 縮小時沒有人在看，稍後再問一次就好 / Nobody is looking at a minimized window, so just ask again later.
    if (isVisible() && window()->isMinimized()) {
        timer_->start(kMinimumGapMs);
        return;
    }
    repository_->run(worktreeListArguments(), GitRepository::Lane::Read, this, [this](bool ok, const QByteArray& output, const QString&) {
        fill(ok ? parseWorktrees(output) : QList<GitWorktree>());
        readStates();
        readRequests();
        if (waiting_ && !worktrees_.isEmpty()) {
            newWorktree(*std::exchange(waiting_, {}));
        }
    });
}

void GitWorktreesDialog::readStates() {
    QStringList paths;
    for (const GitWorktree& worktree : std::as_const(worktrees_)) {
        if (!worktree.missing && !worktree.bare) {
            paths.append(worktree.path);
        }
    }
    if (!reading_ && !paths.isEmpty()) {
        reading_ = true;
        readNext(paths, QDeadlineTimer::current().deadline());
    }
}

void GitWorktreesDialog::readNext(QStringList waiting, qint64 startedAt) {
    if (waiting.isEmpty()) {
        reading_ = false;
        timer_->start(static_cast<int>(std::max(kMinimumGapMs, (QDeadlineTimer::current().deadline() - startedAt) * kCostShare)));
        return;
    }
    const QString path = waiting.takeFirst();
    auto* watcher = new QFutureWatcher<WorktreeState>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path, waiting, startedAt] {
        watcher->deleteLater();
        states_.insert(pathKey(path), watcher->result());
        for (int row = 0; row < worktrees_.size(); ++row) {
            if (pathKey(worktrees_.at(row).path) == pathKey(path)) {
                showState(list_->topLevelItem(row), worktrees_.at(row));
            }
        }
        readNext(waiting, startedAt);
    });
    GitContext git = checkpointContext(path);
    git.cancelled = cancelled_;
    watcher->setFuture(QtConcurrent::run(overviewPool(), &readWorktreeState, git, hooks_.checkpointsFolder, savedSeenRule()));
}

void GitWorktreesDialog::readRequests() {
    if (readingRequests_ || worktrees_.isEmpty() || (requestsRead_.isValid() && !requestsRead_.hasExpired(kRequestsGapMs))) {
        return;
    }
    struct Found {
        std::optional<RequestClient> client;
        QHash<QString, BranchRequest> requests;
    };
    readingRequests_ = true;
    QStringList branches;
    for (const GitWorktree& worktree : std::as_const(worktrees_)) {
        if (!worktree.branch.isEmpty()) {
            branches.append(worktree.branch);
        }
    }
    auto* watcher = new QFutureWatcher<Found>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const Found found = watcher->result();
        readingRequests_ = false;
        requestsRead_.start();
        requests_ = found.requests;
        forge_ = found.client ? found.client->forge : Forge::GitHub;
        list_->setColumnHidden(RequestColumn, !found.client);
        for (int row = 0; row < worktrees_.size(); ++row) {
            showRequest(list_->topLevelItem(row), worktrees_.at(row));
        }
    });
    GitContext git = checkpointContext(worktrees_.constFirst().path);
    git.cancelled = cancelled_;
    watcher->setFuture(QtConcurrent::run(requestsPool(), [git, branches, fixed = hooks_.client] {
        Found found{fixed ? fixed : findRequestClient(git), {}};
        for (const QString& branch : found.client ? branches : QStringList()) {
            if (const std::optional<BranchRequest> request = git.cancelled->load() ? std::nullopt : readBranchRequest(*found.client, git, branch)) {
                found.requests.insert(branch, *request);
            }
        }
        return found;
    }));
}

void GitWorktreesDialog::showRequest(QTreeWidgetItem* item, const GitWorktree& worktree) const {
    const auto found = requests_.constFind(worktree.branch);
    const bool some = !worktree.branch.isEmpty() && found != requests_.cend();
    const Theme& theme = currentTheme();
    item->setText(RequestColumn, some ? requestText(*found, forge_) : QString());
    item->setToolTip(RequestColumn, some ? Qt::convertFromPlainText(found->url) : QString());
    item->setForeground(RequestColumn, some && hasFailedChecks(*found) ? theme.error : some && found->state == u"OPEN" ? theme.foreground : theme.mutedForeground);
}

void GitWorktreesDialog::cleanUp() {
    WorktreeCleanupDialog dialog(repository_, {worktrees_, hooks_.client}, this);
    connect(&dialog, &WorktreeCleanupDialog::removed, this, &GitWorktreesDialog::refresh);
    dialog.exec();
}

void GitWorktreesDialog::showAgents() {
    const Theme& theme = currentTheme();
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        list_->topLevelItem(row)->setText(AgentColumn, {});
        list_->topLevelItem(row)->setIcon(AgentColumn, {});
    }
    for (const AgentSession& agent : hooks_.agents->everywhere()) {
        // 工作樹可能放在另一個裡面，選最靠近的 / Worktrees may be nested, so take the innermost one.
        int best = -1;
        for (int row = 0; row < worktrees_.size(); ++row) {
            const QString root = pathKey(worktrees_.at(row).path);
            const QString folder = pathKey(agent.folder);
            if ((folder == root || folder.startsWith(root + u'/')) && (best < 0 || root.size() > pathKey(worktrees_.at(best).path).size())) {
                best = row;
            }
        }
        QTreeWidgetItem* item = list_->topLevelItem(best);
        // 同一個工作樹裡有好幾個時，等你的優先 / With several in one worktree, one that needs you comes first.
        if (item == nullptr || (!item->text(AgentColumn).isEmpty() && agent.phase != AgentSession::Phase::Waiting)) {
            continue;
        }
        item->setText(AgentColumn, agentText(agent));
        item->setIcon(AgentColumn, agentIcon(agent.phase));
        item->setToolTip(AgentColumn, Qt::convertFromPlainText(agent.message));
        item->setForeground(AgentColumn, agent.phase == AgentSession::Phase::Waiting ? theme.warning : theme.foreground);
    }
}

void GitWorktreesDialog::showProgress(QTreeWidgetItem* item, const WorktreeState& state) const {
    if (!state.progress) {
        item->setText(ProgressColumn, {});
        item->setToolTip(ProgressColumn, {});
        return;
    }
    const QString text = state.waitsForReview() ? tr("Ready: %1").arg(state.progress->text) : state.progress->text;
    // 清單從左邊省略，是為了資料夾；這一欄要留開頭 / The list elides on the left for the sake of the folders, while this column keeps its beginning.
    item->setText(ProgressColumn, list_->fontMetrics().elidedText(text, Qt::ElideRight, scaled(kProgressWidth)));
    item->setToolTip(ProgressColumn, Qt::convertFromPlainText(tr("%1 (%2)").arg(text, timeAgo(state.progress->at))));
}

void GitWorktreesDialog::showState(QTreeWidgetItem* item, const GitWorktree& worktree) const {
    const auto found = states_.constFind(pathKey(worktree.path));
    if (found == states_.cend()) {
        item->setText(ReviewColumn, worktree.missing || worktree.bare ? QString() : tr("Reading…"));
        return;
    }
    const Theme& theme = currentTheme();
    const bool failed = !found->error.isEmpty();
    item->setText(ReviewColumn, failed ? tr("Could not be read") : QLocale().toString(found->unseen));
    item->setToolTip(ReviewColumn, Qt::convertFromPlainText(found->error));
    item->setForeground(ReviewColumn, failed || found->unseen == 0 ? theme.mutedForeground : theme.foreground);
    item->setText(ChangedColumn, found->changed.isValid() ? timeAgo(found->changed) : QString());
    item->setToolTip(ChangedColumn, found->changed.isValid() ? QLocale().toString(found->changed.toLocalTime(), QLocale::ShortFormat) : QString());
    showProgress(item, *found);
    item->setText(TestsColumn, testsText(*found));
    item->setToolTip(TestsColumn, found->tests ? Qt::convertFromPlainText(found->tests->title) : QString());
    item->setForeground(TestsColumn, !found->tests || found->testsAreOld() ? theme.mutedForeground : found->tests->failed > 0 ? theme.error : theme.foreground);
}

void GitWorktreesDialog::fill(const QList<GitWorktree>& worktrees) {
    if (worktrees == worktrees_) {
        return;
    }
    // 定期更新時留在原本選的那一個 / Regular updates keep the same one selected.
    const QString selected = current() != nullptr ? pathKey(current()->path) : QString();
    const auto marked = markedTrees();
    const QSignalBlocker block(list_);
    worktrees_ = worktrees;
    list_->clear();
    for (const GitWorktree& worktree : worktrees) {
        const QString branch = worktree.branch.isEmpty() && !worktree.bare ? tr("detached") : worktree.branch;
        auto* item = new QTreeWidgetItem(list_, {QDir::toNativeSeparators(worktree.path), branch});
        if (!worktree.bare) {
            const bool checked = std::any_of(marked.begin(), marked.end(), [&worktree](const GitWorktree& tree) {
                return pathKey(tree.path) == pathKey(worktree.path);
            });
            item->setCheckState(FolderColumn, checked ? Qt::Checked : Qt::Unchecked);
        }
        item->setToolTip(FolderColumn, item->text(FolderColumn));
        item->setToolTip(BranchColumn, worktree.head.left(kShortCommit));
        item->setText(StatusColumn, stateText(worktree));
        showState(item, worktree);
        showRequest(item, worktree);
        if (pathKey(worktree.path) == selected) {
            list_->setCurrentItem(item);
        }
        if (pathKey(worktree.path) == pathKey(repository_->root())) {
            QFont bold = item->font(0);
            bold.setBold(true);
            item->setFont(0, bold);
        }
    }
    if (hooks_.agents != nullptr) {
        showAgents();
    }
    if (list_->currentItem() == nullptr) {
        list_->setCurrentItem(list_->topLevelItem(0));
    }
    updatePairs();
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
    fromIssue_->setEnabled(!worktrees_.isEmpty());
    cleanUp_->setEnabled(worktrees_.size() > 1);
    review_->setEnabled(worktree && !worktree->missing && !worktree->bare);
    compare_->setEnabled(worktree && !worktree->missing && !worktree->bare && !hooks_.checkpointsFolder.isEmpty()
                         && std::any_of(worktrees_.cbegin(), worktrees_.cend(), [worktree](const GitWorktree& other) {
                                return !other.missing && !other.bare && other.path != worktree->path;
                            }));
    start_->setEnabled(worktree && !worktree->missing && !worktree->bare);
    openButton_->setEnabled(worktree && !here && !worktree->missing && !worktree->bare);
    remove_->setEnabled(worktree && !here && !worktree->main && !worktree->locked);
}

void GitWorktreesDialog::reviewCurrent() {
    if (review_->isEnabled() && hooks_.review) {
        const QString path = current()->path;
        hooks_.review(path);
    }
}

void GitWorktreesDialog::openCurrent() {
    if (openButton_->isEnabled() && hooks_.open) {
        // 開到同一個視窗會關掉這個對話框，先複製路徑 / Opening in this window closes the dialog, so the path is copied first.
        const QString path = current()->path;
        hooks_.open(path);
    }
}

void GitWorktreesDialog::startAgent(const QString& prompt) {
    if (!start_->isEnabled()) {
        return;
    }
    const QString path = current()->path;
    StartAgentDialog dialog(path, worktrees_.first().path, prompt, this);
    if (dialog.exec() == QDialog::Accepted) {
        hooks_.launch(path, dialog.value());
    }
}

void GitWorktreesDialog::newWorktree(const WorktreeStart& start) {
    if (worktrees_.isEmpty()) {
        waiting_ = start;
        return;
    }
    const auto found = std::find_if(worktrees_.cbegin(), worktrees_.cend(), [&start](const GitWorktree& worktree) { return worktree.branch == start.branch; });
    if (found == worktrees_.cend()) {
        addWorktree(start);
        return;
    }
    list_->setCurrentItem(list_->topLevelItem(static_cast<int>(found - worktrees_.cbegin())));
    startAgent(start.prompt);
}

void GitWorktreesDialog::addWorktree(const WorktreeStart& start) {
    repository_->run({QStringLiteral("branch"), QStringLiteral("-a"), QStringLiteral("--format=%(HEAD)%00%(refname)%00%(upstream:short)")},
                     GitRepository::Lane::Read, this, [this, start](bool ok, const QByteArray& output, const QString&) {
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
        askNewWorktree(available, starts, start);
    });
}

void GitWorktreesDialog::askNewWorktree(const QStringList& branches, const QStringList& starts, const WorktreeStart& start) {
    if (worktrees_.isEmpty()) {
        return;
    }
    NewWorktreeDialog dialog(this, worktrees_.first().path, branches, starts, repository_->status().branch);
    if (!start.branch.isEmpty()) {
        dialog.fillIn(start);
    }
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const NewWorktree worktree = dialog.value();
    repository_->runCommand(tr("New Worktree"), addWorktreeArguments(worktree), {},
                            [guard = QPointer(this), repository = repository_, main = worktrees_.first().path, path = worktree.path, files = dialog.files(),
                             open = dialog.openAfterwards(), request = dialog.agent()](bool ok) {
        if (guard) {
            guard->refresh();
        }
        // 對話框關掉了也要複製完，工作樹已經在了 / The files are copied even when the dialog is closed, since the worktree is there.
        copyIntoWorktree(repository, main, path, ok ? files : QStringList(), [guard, path, ok, open, request] {
            if (!guard || !ok || !open) {
                return;
            }
            if (!request.isEmpty() && guard->hooks_.launch) {
                guard->hooks_.launch(path, request);
            } else if (guard->hooks_.open) {
                guard->hooks_.open(path);
            }
        });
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
    auto error = std::make_shared<QString>();
    repository_->runTask(GitRepository::Lane::Write, repository_, [worktree, changed, error](const GitContext& git) { *error = removeWorktree(git, worktree, changed); },
                         [guard = QPointer(this), repository = repository_, folder, error] {
        emit repository->log(error->isEmpty() ? tr("Removed the worktree %1").arg(folder) : *error);
        emit repository->commandFinished(error->isEmpty(), tr("Remove Worktree"), *error);
        repository->scheduleRefresh();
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
