#include "ui/PullRequestsPanel.h"

#include "core/GitRemotes.h"
#include "core/GitWorker.h"
#include "core/ProcessCleanup.h"
#include "core/Settings.h"
#include "ui/DiffView.h"
#include "ui/IconButton.h"
#include "ui/PullRequestFeedbackViews.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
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

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace je {

namespace {

constexpr int kListTimeoutMs = 60000;
constexpr qsizetype kMaxLogOutput = 8 * 1024 * 1024;
constexpr int kDiffTimeoutMs = 120000;
constexpr int kCreateTimeoutMs = 120000;
// 方向鍵快速掃過清單時，只載入停下來的那一筆 / Arrowing quickly through the list loads only the row it stops on.
constexpr int kSelectDelayMs = 250;
constexpr int kNumberRole = Qt::UserRole + 1;
constexpr int kPathRole = Qt::UserRole + 3;
constexpr qsizetype kMaxErrorChars = 300;
constexpr int kDialogDesignWidth = 520;
constexpr int kBodyDesignHeight = 160;
constexpr int kListStretch = 2;
constexpr int kDetailsStretch = 3;
constexpr char kStateKey[] = "pullRequests/state";
constexpr char kScopeKey[] = "pullRequests/scope";
enum Tab { kDescriptionTab, kCommentsTab, kThreadsTab, kChecksTab, kFilesTab };
enum Column { kTitleColumn, kAuthorColumn, kBranchColumn, kStateColumn, kReviewColumn, kUpdatedColumn };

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

/// 一次執行收到的輸出 / What one run printed.
struct Capture {
    QByteArray output;
    QByteArray errors;
    bool failed = false;
};

// 標準輸出超過上限或逾時就停掉程序，紀錄則只留結尾；連線以 context 為接收者，程序退休時一併斷開
// The process is stopped when its output passes the limit or it times out, while a log only keeps its end. The connections use
// context as their receiver, so retiring the process cuts them too.
std::shared_ptr<Capture> capture(QProcess* process, QObject* context, qsizetype limit, int timeoutMs, bool keepsEnd) {
    auto captured = std::make_shared<Capture>();
    QObject::connect(process, &QProcess::readyReadStandardOutput, context, [process, captured, limit, keepsEnd] {
        captured->output.append(process->readAllStandardOutput());
        if (captured->output.size() > limit && keepsEnd) {
            captured->output = captured->output.last(limit / 2);
        } else if (captured->output.size() > limit) {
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

QString checksText(const QList<PullRequestCheck>& checks) {
    if (checks.isEmpty()) {
        return PullRequestsPanel::tr("No checks");
    }
    const CheckCounts counts = countChecks(checks);
    return PullRequestsPanel::tr("Checks: %1 passed, %2 failed, %3 pending, %4 skipped")
        .arg(counts.passed).arg(counts.failed).arg(counts.pending).arg(counts.skipped);
}

QTreeWidgetItem* requestItem(QTreeWidget* list, const PullRequest& request, const QString& number) {
    const QString updated = request.updated.isValid() ? QLocale().toString(request.updated.toLocalTime(), QLocale::ShortFormat) : QString();
    auto* item = new QTreeWidgetItem(list, {number + u' ' + request.title, request.author,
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
    list_ = pullRequestTree(splitter, {tr("Pull Request"), tr("Author"), tr("Branches"), tr("State"), tr("Review"), tr("Updated")}, "pullRequestList");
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
    // 還在跑的程序交給事件迴圈回收，介面執行緒不等它 / Running processes are reaped by the event loop; the UI thread
    // never waits for them.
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
    threads_ = new PullRequestThreadsView(tabs_);
    checks_ = new PullRequestChecksView(tabs_);
    files_ = pullRequestTree(tabs_, {tr("File")}, "pullRequestFiles");
    tabs_->addTab(description_, tr("Description"));
    tabs_->addTab(comments_, tr("Comments"));
    tabs_->addTab(threads_, tr("Line Comments"));
    tabs_->addTab(checks_, tr("Checks"));
    tabs_->addTab(files_, tr("Files"));
    connect(checks_, &PullRequestChecksView::logWanted, this, &PullRequestsPanel::loadLog);
    connect(checks_, &PullRequestChecksView::sendRequested, this, [this](const QString& check, const QString& log) {
        emit sendRequested(failedCheckText(shown_.summary, numberText(shown_.summary.number), check, log));
    });
    connect(threads_, &PullRequestThreadsView::sendRequested, this, &PullRequestsPanel::sendRequested);
    connect(threads_, &PullRequestThreadsView::reviewRequested, this, &PullRequestsPanel::review);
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
    process->setProcessEnvironment(forgeEnvironment(QProcessEnvironment::systemEnvironment()));
    const auto captured = capture(process, this, limit, timeoutMs, slot == Slot::Log);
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
    resolving_ = false;
    ready_ = false;
    others_.clear();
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
        showStatus(tr("Open a project in a Git repository with a GitHub or GitLab remote to see its pull requests."));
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

void PullRequestsPanel::loadList() {
    showStatus(pick(tr("Loading pull requests…"), tr("Loading merge requests…")));
    const auto state = static_cast<PullRequestState>(state_->currentIndex());
    const auto scope = static_cast<PullRequestScope>(scope_->currentIndex());
    run(Slot::List, forge_ == Forge::GitLab ? mergeRequestListArguments(state, scope) : pullRequestListArguments(state, scope),
        kMaxPullRequestOutput, kListTimeoutMs,
        [this](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            showFailure(error);
            return;
        }
        const auto requests = forge_ == Forge::GitLab ? parseMergeRequests(output) : parsePullRequests(output);
        if (!requests) {
            showStatus(pick(tr("The GitHub CLI returned an unexpected answer."), tr("The GitLab CLI returned an unexpected answer.")));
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
        QTreeWidgetItem* item = requestItem(list_, request, numberText(request.number));
        if (request.number == selected) {
            current = item;
        }
    }
    list_->setCurrentItem(current != nullptr ? current : list_->topLevelItem(0));
    applyFilter();
    const int count = static_cast<int>(requests.size());
    showStatus(count == 0 ? pick(tr("No pull requests match."), tr("No merge requests match."))
                          : pick(tr("%n pull request(s)", nullptr, count), tr("%n merge request(s)", nullptr, count)));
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
    loadFiles(number);
    if (forge_ == Forge::GitLab) {
        loadMergeRequest(number);
        return;
    }
    run(Slot::Details, pullRequestViewArguments(number), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString& error) {
        const auto details = ok ? parsePullRequestDetails(output) : std::nullopt;
        if (number != selectedNumber()) {
            return;
        }
        if (!details) {
            showDetailsFailure(error);
            return;
        }
        showDetails(*details);
    });
}

void PullRequestsPanel::showDetailsFailure(const QString& error) {
    meta_->setText(tr("The details could not be loaded: %1").arg(shortError(error)));
}

// 留言與管線各要另一次請求，先顯示已經有的，其他的到了再補 / Comments and the pipeline each take another request: what is
// here is shown first and the rest is added as it arrives.
void PullRequestsPanel::loadMergeRequest(int number) {
    run(Slot::Details, mergeRequestViewArguments(number), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString& error) {
        const auto result = ok ? parseMergeRequestDetails(output) : std::nullopt;
        if (number != selectedNumber()) {
            return;
        }
        if (!result) {
            showDetailsFailure(error);
            return;
        }
        showDetails(result->details);
        loadMergeRequestParts(number, result->pipeline);
    });
}

void PullRequestsPanel::loadMergeRequestParts(int number, const PipelineRef& pipeline) {
    run(Slot::Comments, mergeRequestNotesArguments(number), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString&) {
        if (ok && number == shown_.summary.number) {
            shown_.comments = parseMergeRequestNotes(output);
            showComments(shown_.comments);
        }
    });
    if (pipeline.id <= 0) {
        return;
    }
    run(Slot::Checks, pipelineJobsArguments(pipeline), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString&) {
        if (ok && number == shown_.summary.number) {
            shown_.checks = parsePipelineJobs(output);
            showChecks(shown_.checks);
            showMeta();
        }
    });
}

void PullRequestsPanel::clearDetails() {
    shown_ = {};
    title_->clear();
    meta_->setText(pick(tr("Select a pull request to see its details."), tr("Select a merge request to see its details.")));
    showMarkdown(description_, {});
    showMarkdown(comments_, {});
    showChecks({});
    showThreads({});
    files_->clear();
    tabs_->setTabText(kCommentsTab, tr("Comments"));
    tabs_->setTabText(kFilesTab, tr("Files"));
}

void PullRequestsPanel::showDetails(const PullRequestDetails& details) {
    shown_ = details;
    title_->setText(numberText(details.summary.number) + u' ' + details.summary.title);
    showMeta();
    const QString body = details.body.trimmed();
    showMarkdown(description_, body.isEmpty() ? QStringLiteral("*%1*").arg(tr("No description provided.")) : body);
    showChecks(details.checks);
    showComments(details.comments);
    showThreads({});
    loadThreads();
}

void PullRequestsPanel::showMeta() {
    const PullRequest& summary = shown_.summary;
    QStringList facts{tr("%1 wants to merge %2 into %3").arg(summary.author, summary.headRef, summary.baseRef), stateText(summary)};
    if (const QString review = reviewText(summary.reviewDecision); !review.isEmpty()) {
        facts.append(review);
    }
    if (shown_.additions >= 0) {
        facts.append(QStringLiteral("+%1 −%2").arg(shown_.additions).arg(shown_.deletions));
    }
    facts.append(checksText(shown_.checks));
    meta_->setText(facts.join(QStringLiteral(" · ")));
}

void PullRequestsPanel::showChecks(const QList<PullRequestCheck>& checks) {
    checks_->setChecks(checks);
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

// 整次執行還沒結束時沒有「失敗步驟的紀錄」，改讀那一個工作的完整紀錄
// While the whole run is still going there is no "log of the failed steps"; the whole log of that one job is read instead.
void PullRequestsPanel::loadLog(const PullRequestCheck& check) {
    const PullRequest request = shown_.summary;
    const auto finish = [this, job = check.job](bool ok, const QByteArray& output, const QString& error) {
        if (ok) {
            checks_->showLog(job, readJobLog(output));
        } else {
            checks_->showNote(tr("The log could not be loaded: %1").arg(shortError(error)));
        }
    };
    if (forge_ == Forge::GitLab) {
        run(Slot::Log, jobTraceArguments(check), kMaxLogOutput, kDiffTimeoutMs, finish);
        return;
    }
    run(Slot::Log, failedLogArguments(check.job), kMaxLogOutput, kDiffTimeoutMs,
        [this, request, finish, job = check.job](bool ok, const QByteArray& output, const QString& error) {
        const QStringList whole = jobLogArguments(request, job);
        if ((ok && !output.trimmed().isEmpty()) || whole.isEmpty()) {
            finish(ok, output, error);
        } else {
            run(Slot::Log, whole, kMaxLogOutput, kDiffTimeoutMs, finish);
        }
    });
}

void PullRequestsPanel::loadThreads() {
    loadThreadPage({}, 1, {});
}

// 一頁一頁問完才顯示，選取的項目才不會因為後面的頁而跳動 / Shown once every page is there, so that a later page does not move the selection.
void PullRequestsPanel::loadThreadPage(const QList<ReviewThread>& earlier, int page, const QString& cursor) {
    const PullRequest request = shown_.summary;
    const bool gitLab = forge_ == Forge::GitLab;
    const QStringList arguments = gitLab ? mergeRequestDiscussionsArguments(request.number, page) : reviewThreadsArguments(request, cursor);
    if (arguments.isEmpty()) {
        return;
    }
    threads_->showNote(tr("Loading the comments…"));
    run(Slot::Threads, arguments, kMaxPullRequestOutput, kListTimeoutMs,
        [this, request, gitLab, earlier, page](bool ok, const QByteArray& output, const QString& error) {
        if (request.number != shown_.summary.number) {
            return;
        }
        const auto found = !ok ? std::nullopt : gitLab ? parseDiscussions(output, request.url, shown_.head) : parseReviewThreads(output);
        const QList<ReviewThread> threads = earlier + (found ? found->threads : QList<ReviewThread>());
        if (found && found->more && page < kMaxReviewThreadPages) {
            loadThreadPage(threads, page + 1, found->cursor);
            return;
        }
        if (found || page > 1) {
            showThreads(threads);
        }
        if (!found) {
            const QString reason = shortError(error);
            threads_->showNote(page > 1 ? tr("More line comments could not be loaded: %1").arg(reason) : tr("The line comments could not be loaded: %1").arg(reason));
        } else if (found->more) {
            threads_->showNote(tr("Only the first comments are shown. Open the request in the browser to see all of them."));
        }
    });
}

void PullRequestsPanel::showThreads(const QList<ReviewThread>& threads) {
    threads_->setThreads(shown_.summary, numberText(shown_.summary.number), threads);
    const int open = threads_->openCount();
    tabs_->setTabText(kThreadsTab, open == 0 ? tr("Line Comments") : tr("Line Comments (%1)").arg(open));
    placeThreads();
}

// 意見和差異誰先到都可以 / The comments and the diff may arrive in either order.
void PullRequestsPanel::placeThreads() {
    if (diffNumber_ > 0 && diffNumber_ == shown_.summary.number) {
        threads_->placeOldLines(diffText_, shown_.head);
    }
}

// 行號只在那個分支上才對得起來 / The line numbers only fit on that branch.
void PullRequestsPanel::review(const QList<ReviewThread>& threads) {
    const QString branch = repository_->status().branch;
    const QString head = shown_.summary.headRef;
    if (branch != head && !branch.endsWith(u'/' + head)) {
        emit message(tr("Check out %1 first, so that the comments appear at their lines.").arg(head));
        return;
    }
    emit reviewRequested(toReviewComments(threads));
}

// 舊版 gh 沒有 --name-only：改從整份差異取出檔名 / Older gh has no --name-only; the names then come from the whole diff.
void PullRequestsPanel::loadFiles(int number) {
    files_->clear();
    if (forge_ == Forge::GitLab) {
        loadFilesFromDiff(number);
        return;
    }
    run(Slot::Files, pullRequestFilesArguments(number), kMaxPullRequestOutput, kListTimeoutMs,
        [this, number](bool ok, const QByteArray& output, const QString&) {
        if (number != selectedNumber()) {
            return;
        }
        if (ok) {
            showFiles(parseChangedFiles(output));
            return;
        }
        loadFilesFromDiff(number);
    });
}

void PullRequestsPanel::loadFilesFromDiff(int number) {
    fetchDiff(number, [this, number](const QString& diff) {
        if (number == selectedNumber()) {
            QStringList paths;
            for (const FileDiff& file : splitUnifiedDiff(diff)) {
                paths.append(file.path);
            }
            showFiles(paths);
        }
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
    run(Slot::Diff, forge_ == Forge::GitLab ? mergeRequestDiffArguments(number) : pullRequestDiffArguments(number), kMaxPullRequestDiff,
        kDiffTimeoutMs,
        [this, number, next = std::move(next)](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            emit message(tr("The diff of %1 could not be loaded: %2").arg(numberText(number)).arg(shortError(error)));
            return;
        }
        diffNumber_ = number;
        diffText_ = QString::fromUtf8(output);
        placeThreads();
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
    const QString title = numberText(shown_.summary.number) + u' ' + path;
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
    const QStringList command = forge_ == Forge::GitLab ? mergeRequestCheckoutArguments(number) : pullRequestCheckoutArguments(number);
    const QStringList arguments = program_.mid(1) + command;
    emit repository_->log(QStringLiteral("$ %1 %2").arg(pick(QStringLiteral("gh"), QStringLiteral("glab")), command.join(u' ')));
    emit message(tr("Checking out %1…").arg(numberText(number)));
    auto result = std::make_shared<GitOutput>();
    repository_->runTask(GitRepository::Lane::Write, this, [program = program_.first(), arguments, result](const GitContext& context) {
        GitContext client = context;
        client.executable = program;
        client.environment = forgeEnvironment(context.environment);
        *result = runGitWorker(client, arguments);
    }, [this, number, result] {
        const QString text = (QString::fromUtf8(result->data) + result->error).trimmed();
        if (!text.isEmpty()) {
            emit repository_->log(text);
        }
        repository_->scheduleRefresh();
        emit message(result->ok ? tr("Checked out %1").arg(numberText(number))
                                : tr("Checkout of %1 failed: %2").arg(numberText(number), shortError(result->error)));
    });
}

void PullRequestsPanel::createPullRequest() {
    const QString branch = repository_->status().branch;
    if (!repository_->isValid() || branch.isEmpty()) {
        emit message(tr("Check out a local branch of a Git project to create a pull or merge request."));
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
            emit message(tr("Add a GitHub or GitLab remote before creating a pull or merge request."));
            return;
        }
        withProgram([this, context] { askPullRequest(*context); });
    });
}

void PullRequestsPanel::askPullRequest(const CreateContext& context) {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("createPullRequestDialog"));
    dialog.setWindowTitle(pick(tr("Create Pull Request"), tr("Create Merge Request")));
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
                emit guard->message(guard->pick(tr("The push failed, so no pull request was created."),
                                                    tr("The push failed, so no merge request was created.")));
            }
        });
        return;
    }
    const bool gitlab = forge_ == Forge::GitLab;
    const QStringList arguments = gitlab ? mergeRequestCreateArguments() : pullRequestCreateArguments(draft);
    const QByteArray input = gitlab ? mergeRequestCreateBody(draft, body) : body.toUtf8();
    if (arguments.isEmpty() || (gitlab && input.isEmpty())) {
        return;
    }
    emit message(pick(tr("Creating pull request…"), tr("Creating merge request…")));
    run(Slot::Action, arguments, kMaxPullRequestOutput, kCreateTimeoutMs, [this](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            emit message(pick(tr("The pull request could not be created: %1"), tr("The merge request could not be created: %1")).arg(shortError(error)));
            return;
        }
        const QString url = forge_ == Forge::GitLab ? createdMergeRequestUrl(output) : shortError(QString::fromUtf8(output));
        emit message(pick(tr("Created pull request %1"), tr("Created merge request %1")).arg(url));
        refresh();
    }, input);
}

}  // namespace je
