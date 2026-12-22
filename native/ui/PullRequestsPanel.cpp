#include "ui/PullRequestsPanel.h"

#include "core/GitWorker.h"
#include "core/ProcessCleanup.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/DiffView.h"
#include "ui/GitIntegration.h"
#include "ui/IconButton.h"
#include "ui/ItemViewKeys.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace je {

namespace {

constexpr int kListTimeoutMs = 60000;
constexpr int kDiffTimeoutMs = 120000;
constexpr int kCreateTimeoutMs = 120000;
// 方向鍵快速掃過清單時，只載入停下來的那一筆 / Arrowing quickly through the list loads only the row it stops on.
constexpr int kSelectDelayMs = 250;
constexpr int kNumberRole = Qt::UserRole + 1;
constexpr int kLinkRole = Qt::UserRole + 2;
constexpr int kPathRole = Qt::UserRole + 3;
constexpr qsizetype kMaxErrorChars = 300;
constexpr int kDialogDesignWidth = 520;
constexpr int kBodyDesignHeight = 160;
constexpr int kListStretch = 2;
constexpr int kDetailsStretch = 3;
constexpr char kStateKey[] = "pullRequests/state";
constexpr char kScopeKey[] = "pullRequests/scope";
enum Tab { kDescriptionTab, kCommentsTab, kChecksTab, kFilesTab };
enum Column { kTitleColumn, kAuthorColumn, kBranchColumn, kStateColumn, kReviewColumn, kUpdatedColumn };

// 送給 gh 的環境：不詢問、不檢查更新、不上色，git 缺帳密時直接失敗 / The environment for gh: no prompts, no update
// check, no colour, and git fails instead of asking for credentials.
QProcessEnvironment ghEnvironment(QProcessEnvironment environment) {
    environment.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
    environment.insert(QStringLiteral("GH_NO_UPDATE_NOTIFIER"), QStringLiteral("1"));
    environment.insert(QStringLiteral("GH_SPINNER_DISABLED"), QStringLiteral("1"));
    environment.insert(QStringLiteral("NO_COLOR"), QStringLiteral("1"));
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    return environment;
}

QString shortError(const QString& text) {
    return text.trimmed().section(u'\n', 0, 0).trimmed().left(kMaxErrorChars);
}

QString markdownEscaped(const QString& text) {
    QString escaped;
    for (const QChar c : text) {
        if (QStringLiteral("\\`*_{}[]()#+-.!<>|~").contains(c)) {
            escaped.append(u'\\');
        }
        escaped.append(c);
    }
    return escaped;
}

// 只開 http 與 https 連結：Pull Request 的內容來自別人，file: 或其他協定不該被點開
// Only http and https links open: a pull request's text comes from others, so file: and other schemes never do.
void openWebLink(const QUrl& url) {
    if (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")) {
        QDesktopServices::openUrl(url);
    }
}

/// 不載入任何資源的 Markdown 檢視：Windows 上 \\server\share 的圖片路徑會連到別人的主機並送出登入雜湊
/// A Markdown view that loads no resources: on Windows an image path such as \\server\share would contact
/// someone else's host and send a login hash.
class SafeBrowser final : public QTextBrowser {
public:
    explicit SafeBrowser(QWidget* parent) : QTextBrowser(parent) {
        setOpenLinks(false);
        setOpenExternalLinks(false);
        connect(this, &QTextBrowser::anchorClicked, this, &openWebLink);
    }

    QVariant loadResource(int, const QUrl&) override { return {}; }
};

// 內嵌 HTML 一律不解譯 / Embedded HTML is never interpreted.
void showMarkdown(QTextBrowser* view, const QString& markdown) {
    view->document()->setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
}

/// 一次 gh 執行收到的輸出 / What one gh run printed.
struct Capture {
    QByteArray output;
    QByteArray errors;
    bool failed = false;
};

// 標準輸出超過上限或逾時就停掉程序；連線以 context 為接收者，程序退休時一併斷開
// The process is stopped when its output passes the limit or it times out. The connections use context as
// their receiver, so retiring the process cuts them too.
std::shared_ptr<Capture> capture(QProcess* process, QObject* context, qsizetype limit, int timeoutMs) {
    auto captured = std::make_shared<Capture>();
    QObject::connect(process, &QProcess::readyReadStandardOutput, context, [process, captured, limit] {
        captured->output.append(process->readAllStandardOutput());
        if (captured->output.size() > limit) {
            captured->failed = true;
            process->kill();
        }
    });
    QObject::connect(process, &QProcess::readyReadStandardError, context, [process, captured] {
        const QByteArray chunk = process->readAllStandardError();
        if (captured->errors.size() < kMaxPullRequestOutput) {
            captured->errors.append(chunk);
        }
    });
    QTimer::singleShot(timeoutMs, process, [process, captured] {
        captured->failed = true;
        process->kill();
    });
    return captured;
}

QTreeWidget* tree(QWidget* parent, const QStringList& headers, const char* name) {
    auto* view = new QTreeWidget(parent);
    view->setObjectName(QLatin1String(name));
    view->setHeaderLabels(headers);
    view->setRootIsDecorated(false);
    view->setUniformRowHeights(true);
    view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    view->header()->setStretchLastSection(true);
    new ReturnActivatesItem(view);
    return view;
}

QToolButton* toolButton(QWidget* parent, QHBoxLayout* bar, IconId id, const QString& text) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    bar->addWidget(button);
    return showIconOnly(button, id);
}

QString stateText(const PullRequest& request) {
    if (request.state == QLatin1String("MERGED")) {
        return PullRequestsPanel::tr("Merged");
    }
    if (request.state == QLatin1String("CLOSED")) {
        return PullRequestsPanel::tr("Closed");
    }
    return request.draft ? PullRequestsPanel::tr("Draft") : PullRequestsPanel::tr("Open");
}

QString reviewText(const QString& decision) {
    if (decision == QLatin1String("APPROVED")) {
        return PullRequestsPanel::tr("Approved");
    }
    if (decision == QLatin1String("CHANGES_REQUESTED")) {
        return PullRequestsPanel::tr("Changes requested");
    }
    return decision == QLatin1String("REVIEW_REQUIRED") || decision == QLatin1String("COMMENTED") ? PullRequestsPanel::tr("Review required")
                                                                                                    : QString();
}

QString outcomeText(CheckOutcome outcome) {
    switch (outcome) {
    case CheckOutcome::Passed: return PullRequestsPanel::tr("Passed");
    case CheckOutcome::Failed: return PullRequestsPanel::tr("Failed");
    case CheckOutcome::Skipped: return PullRequestsPanel::tr("Skipped");
    case CheckOutcome::Pending: break;
    }
    return PullRequestsPanel::tr("Pending");
}

QString checksText(const QList<PullRequestCheck>& checks) {
    if (checks.isEmpty()) {
        return PullRequestsPanel::tr("No checks");
    }
    const CheckCounts counts = countChecks(checks);
    return PullRequestsPanel::tr("Checks: %1 passed, %2 failed, %3 pending, %4 skipped")
        .arg(counts.passed).arg(counts.failed).arg(counts.pending).arg(counts.skipped);
}

QTreeWidgetItem* requestItem(QTreeWidget* list, const PullRequest& request) {
    const QString updated = request.updated.isValid() ? QLocale().toString(request.updated.toLocalTime(), QLocale::ShortFormat) : QString();
    auto* item = new QTreeWidgetItem(list, {QStringLiteral("#%1 %2").arg(request.number).arg(request.title), request.author,
                                            request.headRef + QStringLiteral(" → ") + request.baseRef, stateText(request),
                                            reviewText(request.reviewDecision), updated});
    item->setData(kTitleColumn, kNumberRole, request.number);
    item->setToolTip(kTitleColumn, request.title);
    return item;
}

}  // namespace

/// 建立對話框需要的倉庫資訊 / The repository facts the create dialog needs.
struct PullRequestsPanel::CreateContext {
    QString branch;
    QStringList branches;
    QStringList remotes;
    QString subject;
    QString upstream;
    bool needsPush = false;
};

PullRequestsPanel::PullRequestsPanel(GitRepository* repository, GitRepository::SaveAll saveAll, QStringList command, QWidget* parent)
    : QWidget(parent), repository_(repository), saveAll_(std::move(saveAll)), command_(std::move(command)),
      fixedCommand_(!command_.isEmpty()), program_(command_), root_(repository->root()), selectTimer_(new QTimer(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createToolBar());
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("pullRequestStatus"));
    status_->setWordWrap(true);
    status_->setContentsMargins(toolBarMargins());
    layout->addWidget(status_);
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    list_ = tree(splitter, {tr("Pull Request"), tr("Author"), tr("Branches"), tr("State"), tr("Review"), tr("Updated")}, "pullRequestList");
    list_->header()->setSectionResizeMode(kTitleColumn, QHeaderView::Interactive);
    list_->setColumnWidth(kTitleColumn, scaled(kDialogDesignWidth) / 2);
    splitter->addWidget(list_);
    splitter->addWidget(createDetails());
    splitter->setStretchFactor(0, kListStretch);
    splitter->setStretchFactor(1, kDetailsStretch);
    layout->addWidget(splitter, 1);
    selectTimer_->setSingleShot(true);
    selectTimer_->setInterval(kSelectDelayMs);
    connect(selectTimer_, &QTimer::timeout, this, &PullRequestsPanel::selectionChanged);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this] {
        updateButtons();
        selectTimer_->start();
    });
    connect(repository_, &GitRepository::rootChanged, this, &PullRequestsPanel::projectChanged);
    connect(repository_, &GitRepository::statusChanged, this, &PullRequestsPanel::updateButtons);
    clearDetails();
    updateButtons();
}

PullRequestsPanel::~PullRequestsPanel() {
    // 還在跑的 gh 交給事件迴圈回收，介面執行緒不等它 / Running gh processes are reaped by the event loop; the UI
    // thread never waits for them.
    cancelAll();
}

QWidget* PullRequestsPanel::createToolBar() {
    auto* host = new QWidget(this);
    auto* bar = new QHBoxLayout(host);
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    auto* refreshButton = toolButton(host, bar, IconId::Refresh, tr("Refresh"));
    state_ = new QComboBox(host);
    state_->addItems({tr("Open"), tr("Closed"), tr("Merged"), tr("All")});
    scope_ = new QComboBox(host);
    state_->setObjectName(QStringLiteral("pullRequestState"));
    scope_->setObjectName(QStringLiteral("pullRequestScope"));
    scope_->addItems({tr("All authors"), tr("Created by me"), tr("Review requested")});
    const auto settings = openSettings();
    state_->setCurrentIndex(std::clamp(settings->value(QLatin1String(kStateKey)).toInt(), 0, state_->count() - 1));
    scope_->setCurrentIndex(std::clamp(settings->value(QLatin1String(kScopeKey)).toInt(), 0, scope_->count() - 1));
    filter_ = new QLineEdit(host);
    filter_->setPlaceholderText(tr("Filter by title, author, branch or #number"));
    filter_->setClearButtonEnabled(true);
    bar->addWidget(state_);
    bar->addWidget(scope_);
    bar->addWidget(filter_, 1);
    browse_ = toolButton(host, bar, IconId::External, tr("Open in Browser"));
    checkout_ = toolButton(host, bar, IconId::Branch, tr("Checkout"));
    create_ = toolButton(host, bar, IconId::Plus, tr("Create Pull Request…"));
    connect(refreshButton, &QToolButton::clicked, this, &PullRequestsPanel::refresh);
    connect(browse_, &QToolButton::clicked, this, &PullRequestsPanel::openInBrowser);
    connect(checkout_, &QToolButton::clicked, this, [this] { checkout(selectedNumber()); });
    connect(create_, &QToolButton::clicked, this, &PullRequestsPanel::createPullRequest);
    connect(filter_, &QLineEdit::textChanged, this, &PullRequestsPanel::applyFilter);
    for (QComboBox* box : {state_, scope_}) {
        connect(box, &QComboBox::currentIndexChanged, this, [this] {
            const auto stored = openSettings();
            stored->setValue(QLatin1String(kStateKey), state_->currentIndex());
            stored->setValue(QLatin1String(kScopeKey), scope_->currentIndex());
            refresh();
        });
    }
    return host;
}

QWidget* PullRequestsPanel::createDetails() {
    auto* host = new QWidget(this);
    auto* layout = new QVBoxLayout(host);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    title_ = new QLabel(host);
    title_->setObjectName(QStringLiteral("pullRequestHeading"));
    title_->setTextFormat(Qt::PlainText);
    title_->setWordWrap(true);
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    meta_ = new QLabel(host);
    meta_->setObjectName(QStringLiteral("pullRequestMeta"));
    meta_->setTextFormat(Qt::PlainText);
    meta_->setWordWrap(true);
    meta_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    tabs_ = new QTabWidget(host);
    tabs_->setDocumentMode(true);
    description_ = new SafeBrowser(tabs_);
    comments_ = new SafeBrowser(tabs_);
    description_->setObjectName(QStringLiteral("pullRequestDescription"));
    comments_->setObjectName(QStringLiteral("pullRequestComments"));
    checks_ = tree(tabs_, {tr("Check"), tr("Status")}, "pullRequestChecks");
    files_ = tree(tabs_, {tr("File")}, "pullRequestFiles");
    tabs_->addTab(description_, tr("Description"));
    tabs_->addTab(comments_, tr("Comments"));
    tabs_->addTab(checks_, tr("Checks"));
    tabs_->addTab(files_, tr("Files"));
    connect(checks_, &QTreeWidget::itemActivated, this, [](QTreeWidgetItem* item) { openWebLink(QUrl(item->data(0, kLinkRole).toString())); });
    connect(files_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString path = item->data(0, kPathRole).toString();
        if (!path.isEmpty() && shown_.summary.number > 0) {
            fetchDiff(shown_.summary.number, [this, path](const QString& diff) { showFileDiff(path, diff); });
        }
    });
    layout->addWidget(title_);
    layout->addWidget(meta_);
    layout->addWidget(tabs_, 1);
    return host;
}

void PullRequestsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (stale_) {
        refresh();
    }
}

void PullRequestsPanel::run(Slot slot, const QStringList& arguments, qsizetype limit, int timeoutMs, Done done, const QByteArray& input) {
    const auto index = static_cast<std::size_t>(slot);
    retireProcess(running_[index], this);
    auto* process = new QProcess(this);
    running_[index] = process;
    process->setProgram(program_.first());
    process->setArguments(program_.mid(1) + arguments);
    process->setWorkingDirectory(root_);
    process->setProcessEnvironment(ghEnvironment(QProcessEnvironment::systemEnvironment()));
    const auto captured = capture(process, this, limit, timeoutMs);
    const auto finish = [this, process, index, captured, done = std::move(done)](bool ok, const QString& reason) {
        process->disconnect(this);
        process->deleteLater();
        captured->output.append(process->readAllStandardOutput());
        captured->errors.append(process->readAllStandardError());
        if (running_[index] == process) {
            running_[index] = nullptr;
        }
        const QString error = reason.isEmpty() ? QString::fromUtf8(captured->errors) : reason;
        done(ok && !captured->failed, captured->output, error);
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) { finish(status == QProcess::NormalExit && code == 0, {}); });
    connect(process, &QProcess::errorOccurred, this, [finish, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(false, process->errorString());
        }
    });
    process->start();
    if (!input.isEmpty() && process->state() != QProcess::NotRunning) {
        process->write(input);
    }
    process->closeWriteChannel();
}

// gh 在工作執行緒上找：逐一檢查 PATH 的資料夾，略過專案內的同名程式 / gh is found on a worker thread: every PATH
// folder is checked and a same-named program inside the project is skipped.
void PullRequestsPanel::withProgram(std::function<void()> next) {
    if (!program_.isEmpty()) {
        next();
        return;
    }
    pending_ = std::move(next);
    if (resolving_) {
        return;
    }
    resolving_ = true;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = root_] {
        watcher->deleteLater();
        resolving_ = false;
        if (root != root_) {
            if (!root_.isEmpty() && pending_) {
                withProgram(std::exchange(pending_, {}));
            }
            return;
        }
        if (watcher->result().isEmpty()) {
            pending_ = {};
            showStatus(tr("The GitHub CLI (gh) was not found on PATH. Install it and run gh auth login."));
            return;
        }
        program_ = {watcher->result()};
        if (auto next = std::exchange(pending_, {})) {
            next();
        }
    });
    watcher->setFuture(QtConcurrent::run([root = root_] {
        return trustedClient(QStringLiteral("gh"), QProcessEnvironment::systemEnvironment(), root);
    }));
}

void PullRequestsPanel::cancelAll() {
    for (auto& process : running_) {
        retireProcess(process, this);
        process = nullptr;
    }
    selectTimer_->stop();
}

// 換專案時停掉舊專案的請求，清單與詳細資料都清空 / A project change stops the old project's requests and empties
// the list and the details.
void PullRequestsPanel::projectChanged() {
    cancelAll();
    root_ = repository_->root();
    signedIn_ = false;
    pending_ = {};
    if (!fixedCommand_) {
        program_.clear();
    }
    requests_.clear();
    list_->clear();
    diffNumber_ = 0;
    diffText_.clear();
    clearDetails();
    updateButtons();
    stale_ = true;
    if (isVisible()) {
        refresh();
    }
}

void PullRequestsPanel::showStatus(const QString& text) {
    status_->setText(text);
}

void PullRequestsPanel::refresh() {
    stale_ = false;
    if (!repository_->isValid() || root_.isEmpty()) {
        showStatus(tr("Open a project in a Git repository with a GitHub remote to see its pull requests."));
        return;
    }
    withProgram([this] {
        if (signedIn_) {
            loadList();
        } else {
            checkSignIn();
        }
    });
}

void PullRequestsPanel::checkSignIn() {
    showStatus(tr("Checking the GitHub CLI sign-in…"));
    run(Slot::List, ghAuthStatusArguments(), kMaxPullRequestOutput, kListTimeoutMs, [this](bool ok, const QByteArray&, const QString&) {
        if (!ok) {
            showStatus(tr("The GitHub CLI is not signed in. Run gh auth login in a terminal, then refresh."));
            return;
        }
        signedIn_ = true;
        loadList();
    });
}

void PullRequestsPanel::showFailure(const QString& error) {
    switch (classifyGhFailure(error)) {
    case GhFailure::NotSignedIn:
        signedIn_ = false;
        showStatus(tr("The GitHub CLI is not signed in. Run gh auth login in a terminal, then refresh."));
        return;
    case GhFailure::NoGitHubRemote:
        showStatus(tr("This repository has no GitHub remote."));
        return;
    case GhFailure::Other: break;
    }
    showStatus(tr("Pull requests could not be listed: %1").arg(shortError(error)));
}

void PullRequestsPanel::loadList() {
    showStatus(tr("Loading pull requests…"));
    const auto state = static_cast<PullRequestState>(state_->currentIndex());
    const auto scope = static_cast<PullRequestScope>(scope_->currentIndex());
    run(Slot::List, pullRequestListArguments(state, scope), kMaxPullRequestOutput, kListTimeoutMs,
        [this](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            showFailure(error);
            return;
        }
        const auto requests = parsePullRequests(output);
        if (!requests) {
            showStatus(tr("The GitHub CLI returned an unexpected answer."));
            return;
        }
        showList(*requests);
    });
}

void PullRequestsPanel::showList(const QList<PullRequest>& requests) {
    const int selected = selectedNumber();
    requests_ = requests;
    // 重新整理後詳細資料與差異也重新載入 / After a refresh the details and the diff are loaded again.
    shown_.summary.number = 0;
    diffNumber_ = 0;
    const QSignalBlocker blocker(list_);
    list_->clear();
    QTreeWidgetItem* current = nullptr;
    for (const PullRequest& request : requests) {
        QTreeWidgetItem* item = requestItem(list_, request);
        if (request.number == selected) {
            current = item;
        }
    }
    list_->setCurrentItem(current != nullptr ? current : list_->topLevelItem(0));
    applyFilter();
    showStatus(requests.isEmpty() ? tr("No pull requests match.") : tr("%n pull request(s)", nullptr, static_cast<int>(requests.size())));
    updateButtons();
    selectTimer_->start();
}

void PullRequestsPanel::applyFilter() {
    const QString filter = filter_->text();
    for (int i = 0; i < list_->topLevelItemCount() && i < requests_.size(); ++i) {
        list_->topLevelItem(i)->setHidden(!pullRequestMatches(requests_.at(i), filter));
    }
}

void PullRequestsPanel::updateButtons() {
    const bool selected = selectedNumber() > 0;
    browse_->setEnabled(selected);
    checkout_->setEnabled(selected && repository_->isValid());
    create_->setEnabled(repository_->isValid() && !repository_->status().branch.isEmpty());
}

int PullRequestsPanel::selectedNumber() const {
    const QTreeWidgetItem* item = list_->currentItem();
    return item != nullptr && !item->isHidden() ? item->data(kTitleColumn, kNumberRole).toInt() : 0;
}

void PullRequestsPanel::selectionChanged() {
    const int number = selectedNumber();
    if (number <= 0) {
        clearDetails();
        return;
    }
    if (number == shown_.summary.number) {
        return;
    }
    run(Slot::Details, pullRequestViewArguments(number), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString& error) {
        const auto details = ok ? parsePullRequestDetails(output) : std::nullopt;
        if (number != selectedNumber()) {
            return;
        }
        if (!details) {
            meta_->setText(tr("The details could not be loaded: %1").arg(shortError(error)));
            return;
        }
        showDetails(*details);
    });
    loadFiles(number);
}

void PullRequestsPanel::clearDetails() {
    shown_ = {};
    title_->clear();
    meta_->setText(tr("Select a pull request to see its details."));
    showMarkdown(description_, {});
    showMarkdown(comments_, {});
    checks_->clear();
    files_->clear();
    tabs_->setTabText(kCommentsTab, tr("Comments"));
    tabs_->setTabText(kChecksTab, tr("Checks"));
    tabs_->setTabText(kFilesTab, tr("Files"));
}

void PullRequestsPanel::showDetails(const PullRequestDetails& details) {
    shown_ = details;
    const PullRequest& summary = details.summary;
    title_->setText(QStringLiteral("#%1 %2").arg(summary.number).arg(summary.title));
    QStringList facts{tr("%1 wants to merge %2 into %3").arg(summary.author, summary.headRef, summary.baseRef), stateText(summary)};
    if (const QString review = reviewText(summary.reviewDecision); !review.isEmpty()) {
        facts.append(review);
    }
    facts.append(QStringLiteral("+%1 −%2").arg(details.additions).arg(details.deletions));
    facts.append(checksText(details.checks));
    meta_->setText(facts.join(QStringLiteral(" · ")));
    const QString body = details.body.trimmed();
    showMarkdown(description_, body.isEmpty() ? QStringLiteral("*%1*").arg(tr("No description provided.")) : body);
    showChecks(details.checks);
    showComments(details.comments);
}

void PullRequestsPanel::showChecks(const QList<PullRequestCheck>& checks) {
    checks_->clear();
    for (const PullRequestCheck& check : checks) {
        auto* item = new QTreeWidgetItem(checks_, {check.name, outcomeText(check.outcome)});
        item->setData(0, kLinkRole, check.link);
        item->setToolTip(0, check.link);
    }
    tabs_->setTabText(kChecksTab, checks.isEmpty() ? tr("Checks") : tr("Checks (%1)").arg(checks.size()));
}

void PullRequestsPanel::showComments(const QList<PullRequestComment>& comments) {
    QStringList parts;
    for (const PullRequestComment& comment : comments) {
        QStringList heading{QStringLiteral("**%1**").arg(markdownEscaped(comment.author))};
        if (comment.reviewState == QLatin1String("APPROVED")) {
            heading.append(tr("approved"));
        } else if (comment.reviewState == QLatin1String("CHANGES_REQUESTED")) {
            heading.append(tr("requested changes"));
        } else if (comment.reviewState == QLatin1String("DISMISSED")) {
            heading.append(tr("review dismissed"));
        }
        if (comment.created.isValid()) {
            heading.append(markdownEscaped(QLocale().toString(comment.created.toLocalTime(), QLocale::ShortFormat)));
        }
        parts.append(heading.join(QStringLiteral(" · ")) + QStringLiteral("\n\n") + comment.body.trimmed());
    }
    showMarkdown(comments_, parts.isEmpty() ? QStringLiteral("*%1*").arg(tr("No comments yet."))
                                                                       : parts.join(QStringLiteral("\n\n---\n\n")));
    tabs_->setTabText(kCommentsTab, comments.isEmpty() ? tr("Comments") : tr("Comments (%1)").arg(comments.size()));
}

// 舊版 gh 沒有 --name-only：改從整份差異取出檔名 / Older gh has no --name-only; the names then come from the whole diff.
void PullRequestsPanel::loadFiles(int number) {
    files_->clear();
    run(Slot::Files, pullRequestFilesArguments(number), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString&) {
        if (number != selectedNumber()) {
            return;
        }
        if (ok) {
            showFiles(parseChangedFiles(output));
            return;
        }
        fetchDiff(number, [this, number](const QString& diff) {
            if (number == selectedNumber()) {
                QStringList paths;
                for (const FileDiff& file : splitUnifiedDiff(diff)) {
                    paths.append(file.path);
                }
                showFiles(paths);
            }
        });
    });
}

void PullRequestsPanel::showFiles(const QStringList& files) {
    files_->clear();
    for (const QString& path : files) {
        auto* item = new QTreeWidgetItem(files_, {path});
        item->setData(0, kPathRole, path);
    }
    tabs_->setTabText(kFilesTab, tr("Files (%1)").arg(files.size()));
}

void PullRequestsPanel::fetchDiff(int number, std::function<void(const QString&)> next) {
    if (number == diffNumber_) {
        next(diffText_);
        return;
    }
    run(Slot::Diff, pullRequestDiffArguments(number), kMaxPullRequestDiff, kDiffTimeoutMs,
        [this, number, next = std::move(next)](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            emit message(tr("The diff of #%1 could not be loaded: %2").arg(number).arg(shortError(error)));
            return;
        }
        diffNumber_ = number;
        diffText_ = QString::fromUtf8(output);
        next(diffText_);
    });
}

// 前後文字由差異區塊拼成，用既有的並排比較顯示；二進位檔或純改名只有統一格式
// The before and after text are rebuilt from the hunks and shown in the existing side-by-side view; binary
// files and pure renames have the unified form only.
void PullRequestsPanel::showFileDiff(const QString& path, const QString& diff) {
    const QList<FileDiff> files = splitUnifiedDiff(diff);
    const auto found = std::find_if(files.begin(), files.end(), [&path](const FileDiff& file) { return file.path == path || file.oldPath == path; });
    if (found == files.end()) {
        emit message(tr("The diff has no changes for %1").arg(path));
        return;
    }
    const QString title = QStringLiteral("#%1 %2").arg(shown_.summary.number).arg(path);
    const DiffSides sides = diffSides(found->text);
    if (!sides.hasHunks) {
        showDiffWindow(window(), title, found->text);
        return;
    }
    const QString before = found->oldPath.isEmpty() ? path : found->oldPath;
    showSideBySideDiff(window(), title, QStringLiteral("%1 (%2)").arg(before, shown_.summary.baseRef), sides.before,
                       QStringLiteral("%1 (%2)").arg(path, shown_.summary.headRef), sides.after, found->text);
}

void PullRequestsPanel::openInBrowser() {
    const int number = selectedNumber();
    for (const PullRequest& request : std::as_const(requests_)) {
        if (request.number == number) {
            openWebLink(QUrl(request.url));
        }
    }
}

// 簽出會改工作目錄：先存檔，再排進 Git 的寫入佇列，和其他 git 寫入不會交錯
// Checkout changes the working tree: save first, then queue it on Git's write lane so it never interleaves with
// other git writes.
void PullRequestsPanel::checkout(int number) {
    if (number <= 0 || program_.isEmpty()) {
        return;
    }
    if (!repository_->prepareWrite(this, saveAll_, [this, number] { checkout(number); })) {
        return;
    }
    startCheckout(number);
}

void PullRequestsPanel::startCheckout(int number) {
    const QStringList arguments = program_.mid(1) + pullRequestCheckoutArguments(number);
    emit repository_->log(QStringLiteral("$ gh %1").arg(pullRequestCheckoutArguments(number).join(u' ')));
    emit message(tr("Checking out pull request #%1…").arg(number));
    auto result = std::make_shared<GitOutput>();
    repository_->runTask(GitRepository::Lane::Write, this, [program = program_.first(), arguments, result](const GitContext& context) {
        GitContext gh = context;
        gh.executable = program;
        gh.environment = ghEnvironment(context.environment);
        *result = runGitWorker(gh, arguments);
    }, [this, number, result] {
        const QString text = (QString::fromUtf8(result->data) + result->error).trimmed();
        if (!text.isEmpty()) {
            emit repository_->log(text);
        }
        repository_->scheduleRefresh();
        emit message(result->ok ? tr("Checked out pull request #%1").arg(number)
                                : tr("Checkout of #%1 failed: %2").arg(number).arg(shortError(result->error)));
    });
}

void PullRequestsPanel::createPullRequest() {
    const QString branch = repository_->status().branch;
    if (!repository_->isValid() || branch.isEmpty()) {
        emit message(tr("Check out a local branch of a Git project to create a pull request."));
        return;
    }
    if (running_[static_cast<std::size_t>(Slot::Action)]) {
        return;
    }
    auto context = std::make_shared<CreateContext>();
    context->branch = branch;
    context->upstream = repository_->status().upstream;
    context->needsPush = context->upstream.isEmpty() || repository_->status().ahead > 0;
    repository_->runTask(GitRepository::Lane::Read, this, [context](const GitContext& git) {
        context->branches = parseRemoteBranchNames(
            runGitWorker(git, {QStringLiteral("for-each-ref"), QStringLiteral("--format=%(refname:lstrip=3)"), QStringLiteral("refs/remotes")}).data);
        context->remotes = parseGitRemotes(runGitWorker(git, {QStringLiteral("remote")}).data);
        context->subject = QString::fromUtf8(runGitWorker(git, {QStringLiteral("log"), QStringLiteral("-1"), QStringLiteral("--format=%s")}).data).trimmed();
    }, [this, context] {
        if (context->remotes.isEmpty()) {
            emit message(tr("Add a GitHub remote before creating a pull request."));
            return;
        }
        withProgram([this, context] { askPullRequest(*context); });
    });
}

void PullRequestsPanel::askPullRequest(const CreateContext& context) {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("createPullRequestDialog"));
    dialog.setWindowTitle(tr("Create Pull Request"));
    dialog.setMinimumWidth(scaled(kDialogDesignWidth));
    auto* form = new QFormLayout(&dialog);
    auto* base = new QComboBox(&dialog);
    base->setObjectName(QStringLiteral("createBase"));
    base->setEditable(true);
    QStringList targets = context.branches;
    targets.removeAll(context.branch);
    base->addItems(targets);
    base->setCurrentText(defaultBaseBranch(targets));
    auto* title = new QLineEdit(context.subject, &dialog);
    title->setObjectName(QStringLiteral("createTitle"));
    auto* body = new QPlainTextEdit(&dialog);
    body->setObjectName(QStringLiteral("createBody"));
    body->setMinimumHeight(scaled(kBodyDesignHeight));
    auto* draft = new QCheckBox(tr("Create as draft"), &dialog);
    const QString remote = context.upstream.isEmpty() ? context.remotes.at(defaultPushRemote(context.remotes)) : context.upstream.section(u'/', 0, 0);
    auto* push = new QCheckBox(tr("Push %1 to %2 first").arg(context.branch, remote), &dialog);
    push->setObjectName(QStringLiteral("createPush"));
    push->setChecked(context.needsPush);
    form->addRow(tr("Base branch:"), base);
    form->addRow(tr("Head branch:"), new QLabel(context.branch, &dialog));
    form->addRow(tr("Title:"), title);
    form->addRow(tr("Description:"), body);
    form->addRow(draft);
    form->addRow(push);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    const auto validate = [&] {
        const QString target = base->currentText().trimmed();
        buttons->button(QDialogButtonBox::Ok)->setEnabled(validBranchName(target) && target != context.branch && !title->text().trimmed().isEmpty());
    };
    connect(base, &QComboBox::currentTextChanged, &dialog, validate);
    connect(title, &QLineEdit::textChanged, &dialog, validate);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    validate();
    if (dialog.exec() != QDialog::Accepted || root_ != repository_->root()) {
        return;
    }
    const QStringList pushArguments = !push->isChecked() ? QStringList()
                                      : context.upstream.isEmpty() ? QStringList{QStringLiteral("push"), QStringLiteral("--set-upstream"), remote, context.branch}
                                                                   : QStringList{QStringLiteral("push")};
    submitPullRequest({base->currentText().trimmed(), context.branch, title->text(), draft->isChecked()}, body->toPlainText(), pushArguments);
}

void PullRequestsPanel::submitPullRequest(const PullRequestDraft& draft, const QString& body, const QStringList& push) {
    if (!push.isEmpty()) {
        repository_->runCommand(tr("Push"), push, {}, [guard = QPointer(this), draft, body, root = root_](bool ok) {
            if (!guard || guard->root_ != root) {
                return;
            }
            if (ok) {
                guard->submitPullRequest(draft, body, {});
            } else {
                emit guard->message(tr("The push failed, so no pull request was created."));
            }
        });
        return;
    }
    const QStringList arguments = pullRequestCreateArguments(draft);
    if (arguments.isEmpty()) {
        return;
    }
    emit message(tr("Creating pull request…"));
    run(Slot::Action, arguments, kMaxPullRequestOutput, kCreateTimeoutMs, [this](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            emit message(tr("The pull request could not be created: %1").arg(shortError(error)));
            return;
        }
        emit message(tr("Created pull request %1").arg(shortError(QString::fromUtf8(output))));
        refresh();
    }, body.toUtf8());
}

}  // namespace je
