#include "ui/TestsPanel.h"
#include "ui/RunJobs.h"
#include "ui/SequenceRuns.h"

#include "core/BackgroundTasks.h"
#include "core/Checkpoints.h"
#include "core/ConsoleProcess.h"
#include "core/RemoteRun.h"
#include "ui/ConsoleOutput.h"
#include "ui/EmptyHint.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include "ui/Theme.h"

#include <QCheckBox>
#include <QDir>
#include <QDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSet>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTextBlock>
#include <QTimer>
#include <QtConcurrentRun>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace je {

namespace {

constexpr int kResultRole = Qt::UserRole + 1;
constexpr int kNameColumn = 0;
constexpr int kTimeColumn = 1;
constexpr int kNameColumnWidth = 420;
constexpr int kMillisecondsPerSecond = 1000;
constexpr int kPageSize = 4096;
constexpr int kBatchSize = 128;
constexpr int kFilterDelayMs = 120;
constexpr int kOutputTailLines = 60;
constexpr int kMaxAnnounced = 20;
// 一次交給代理的上限，再多代理也是一個一個修 / The most that goes to an agent at once, as it fixes them one by one anyway.
constexpr int kMaxSentFailures = 20;

int lastSession = 0;

int nextSession() {
    return ++lastSession;
}

QString outcomeMark(TestCaseResult::Outcome outcome) {
    switch (outcome) {
    case TestCaseResult::Outcome::Passed:
        return QStringLiteral("✓");
    case TestCaseResult::Outcome::Failed:
        return QStringLiteral("✗");
    case TestCaseResult::Outcome::Error:
        return QStringLiteral("!");
    case TestCaseResult::Outcome::Skipped:
        break;
    }
    return QStringLiteral("–");
}

QColor outcomeColour(TestCaseResult::Outcome outcome) {
    const Theme& theme = currentTheme();
    switch (outcome) {
    case TestCaseResult::Outcome::Passed:
        return theme.vcsAdded;
    case TestCaseResult::Outcome::Failed:
    case TestCaseResult::Outcome::Error:
        return theme.errorUnderline;
    case TestCaseResult::Outcome::Skipped:
        break;
    }
    return theme.mutedForeground;
}

QToolButton* toolButton(QWidget* parent, IconId id, const QString& text, const QString& tip, IconTone tone = IconTone::Normal) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    return showIconOnly(button, id, tone);
}

bool isProblem(TestCaseResult::Outcome outcome) {
    return outcome == TestCaseResult::Outcome::Failed || outcome == TestCaseResult::Outcome::Error;
}

}  // namespace

bool sameLocalCommand(const RunCommand& a, const RunCommand& b) {
    return !a.remote && !b.remote && a.program == b.program && a.arguments == b.arguments
           && a.workingDirectory == b.workingDirectory && a.environment == b.environment
           && a.nativeArguments == b.nativeArguments && a.input == b.input;
}

TestConsole::TestConsole(QWidget* parent, BeforeRemoteRun beforeRemote)
    : QWidget(parent),
      runAllButton_(toolButton(this, IconId::Rerun, tr("Run All"), tr("Run every test of the last run again"), IconTone::Success)),
      rerunFailedButton_(toolButton(this, IconId::Refresh, tr("Rerun Failed"), tr("Run only the tests that failed"), IconTone::Error)),
      runSelectedButton_(toolButton(this, IconId::Run, tr("Run Selected"), tr("Run the selected tests"), IconTone::Success)),
      debugButton_(toolButton(this, IconId::Debug, tr("Debug Test"), tr("Debug the selected test and stop where it fails"), IconTone::Success)),
      sendButton_(toolButton(this, IconId::Terminal, tr("Send to Agent"), tr("Put the failed tests in an agent's terminal"))),
      draftButton_(toolButton(this, IconId::Plus, tr("Add to Handoff Draft"),
                              tr("Add selected failures, or all failures if none are selected"))),
      stopButton_(toolButton(this, IconId::Stop, tr("Stop"), tr("Stop the test run"), IconTone::Error)),
      filter_(new QLineEdit(this)),
      showPassed_(new QCheckBox(tr("Show passed"), this)),
      summary_(new QLabel(this)),
      tree_(new QTreeWidget(this)),
      details_(new QPlainTextEdit(this)),
      output_(new ConsoleOutput(this)),
      stack_(new QStackedWidget(this)),
      previous_(toolButton(this, IconId::ArrowLeft, QStringLiteral("‹"), tr("Previous page"))),
      next_(toolButton(this, IconId::ArrowRight, QStringLiteral("›"), tr("Next page"))),
      pageLabel_(new QLabel(this)),
      batch_(new QTimer(this)),
      filterTimer_(new QTimer(this)),
      beforeRemote_(std::move(beforeRemote)) {
    rerunFailedButton_->setObjectName(QStringLiteral("rerunFailed"));
    debugButton_->setObjectName(QStringLiteral("debugTest"));
    sendButton_->setObjectName(QStringLiteral("sendFailures"));
    draftButton_->setObjectName(QStringLiteral("draftFailures"));
    tree_->setUniformRowHeights(true);
    tree_->setHeaderLabels({tr("Test"), tr("Time")});
    tree_->header()->resizeSection(kNameColumn, scaled(kNameColumnWidth));
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    details_->setReadOnly(true);
    details_->setFont(editorFont());
    details_->setLineWrapMode(QPlainTextEdit::NoWrap);
    auto* splitter = new QSplitter(this);
    splitter->addWidget(tree_);
    stack_->addWidget(output_);
    stack_->addWidget(details_);
    splitter->addWidget(stack_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createToolbar());
    layout->addWidget(splitter, 1);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &TestConsole::showDetails);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &TestConsole::showMenu);
    EmptyHint::over(tree_, tr("Run tests to see the results here"));
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, &TestConsole::activate);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] { details_->setFont(editorFont()); });
}

TestConsole::~TestConsole() {
    if (cancel_) {
        cancel_->store(true);
    }
    if (cancelFilter_) {
        cancelFilter_->store(true);
    }
}

QWidget* TestConsole::createToolbar() {
    auto* bar = new QWidget(this);
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    for (QToolButton* button : {runAllButton_, rerunFailedButton_, runSelectedButton_, debugButton_, sendButton_, draftButton_, stopButton_}) {
        layout->addWidget(button);
        button->setEnabled(false);
    }
    filter_->setPlaceholderText(tr("Filter tests"));
    filter_->setClearButtonEnabled(true);
    layout->addWidget(filter_, 1);
    layout->addWidget(showPassed_);
    errorsOnly_ = new QCheckBox(tr("Errors only"), this);
    errorsOnly_->setObjectName(QStringLiteral("testErrorsOnly"));
    layout->addWidget(errorsOnly_);
    connect(errorsOnly_, &QCheckBox::toggled, this, &TestConsole::applyFilter);
    layout->addWidget(summary_);
    showPassed_->setChecked(true);
    for (QWidget* widget : QList<QWidget*>{previous_, pageLabel_, next_}) {
        widget->hide();
        layout->addWidget(widget);
    }
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(kFilterDelayMs);
    batch_->setInterval(1);
    connect(batch_, &QTimer::timeout, this, &TestConsole::populateBatch);
    connect(previous_, &QToolButton::clicked, this, [this] { showPage(page_ - 1); });
    connect(next_, &QToolButton::clicked, this, [this] { showPage(page_ + 1); });
    connect(runAllButton_, &QToolButton::clicked, this, &TestConsole::rerun);
    connect(rerunFailedButton_, &QToolButton::clicked, this, &TestConsole::rerunFailed);
    connect(runSelectedButton_, &QToolButton::clicked, this, &TestConsole::runSelected);
    connect(debugButton_, &QToolButton::clicked, this, &TestConsole::debugSelected);
    connect(sendButton_, &QToolButton::clicked, this, [this] { sendFailures(false); });
    connect(draftButton_, &QToolButton::clicked, this, &TestConsole::addToDraft);
    connect(stopButton_, &QToolButton::clicked, this, &TestConsole::stop);
    connect(filter_, &QLineEdit::textChanged, filterTimer_, qOverload<>(&QTimer::start));
    connect(filterTimer_, &QTimer::timeout, this, &TestConsole::applyFilter);
    connect(showPassed_, &QCheckBox::toggled, this, &TestConsole::applyFilter);
    return bar;
}

bool TestConsole::isRunning() const {
    return phase_ != Phase::Idle;
}

bool TestConsole::fullPassed() const {
    if (isRunning() || !currentProject_ || subset_ || stopped_ || exitCode_ != 0 || results_.isEmpty()
        || totals_.passed != results_.size() || command_.remote || !command_.nativeArguments.isEmpty()) return false;
    const auto module = command_.arguments.indexOf("-m");
    if (module < 0 || command_.arguments.value(module + 1) != "pytest") return true;
    return !sequence_.deselected && sequence_.requested.isEmpty() && sequence_.reliable();
}

void TestConsole::run(const RunCommand& command, int session) {
    if (!isRunning() && !command.program.isEmpty()) {
        if (!currentProject_ || !sameLocalCommand(command_, command)) {
            lastConfigurationRun_.clear();
            ++configuration_;
        }
        currentProject_ = true;
        command_ = command;
        start({}, session);
    }
}

TestSession TestConsole::session() const {
    TestSession session{session_, windowTitle(), isRunning() ? TestSession::State::Running : TestSession::State::Finished,
                        summary_->text(), results_, {}, began_, !stopped_ && !isRunning() && !results_.isEmpty(), subset_, currentProject_};
    if (results_.isEmpty()) {
        QStringList lines;
        for (QTextBlock block = output_->document()->lastBlock(); block.isValid() && lines.size() < kOutputTailLines; block = block.previous()) {
            lines.prepend(block.text());
        }
        session.output = lines.join(u'\n').trimmed();
    }
    return session;
}

void TestConsole::start(QStringList targets, int session) {
    if (isRunning() || command_.program.isEmpty()) {
        return;
    }
    beginRun(!targets.isEmpty(), session, Phase::Preparing);
    prepare(std::move(targets));
}

void TestConsole::beginRun(bool subset, int session, Phase phase) {
    session_ = session > 0 ? session : nextSession();
    subset_ = subset;
    exitCode_ = -1;
    stopped_ = false;
    launched_ = false;
    newerFailure_ = 0;
    began_ = QDateTime::currentDateTimeUtc();
    if (cancelFilter_) {
        cancelFilter_->store(true);
    }
    filterTimer_->stop();
    batch_->stop();
    tree_->clear();
    groups_.clear();
    visible_.clear();
    results_.clear();
    sequence_ = {};
    conditions_.clear();
    failed_.clear();
    totals_ = {};
    previous_->hide();
    next_->hide();
    pageLabel_->hide();
    directory_.reset();
    phase_ = phase;
    const auto name = windowTitle().isEmpty() ? QFileInfo(command_.program).fileName() : windowTitle();
    task_ = BackgroundTasks::instance().start(this, tr("Test %1").arg(name), [this] { stop(); });
    output_->clear();
    details_->clear();
    stack_->setCurrentWidget(output_);
    summary_->setText(tr("Running…"));
    for (QToolButton* button : {runAllButton_, rerunFailedButton_, runSelectedButton_, sendButton_, draftButton_}) {
        button->setEnabled(false);
    }
    stopButton_->setEnabled(true);
    emit runningChanged(true);
}

void TestConsole::prepare(QStringList targets) {
    if (!isRunning()) {
        return;
    }
    phase_ = Phase::Preparing;
    auto* watcher = new QFutureWatcher<PreparedTests>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, id = task_] {
        watcher->deleteLater();
        if (id != task_) {
            return;
        }
        const auto prepared = watcher->result();
        directory_ = prepared.directory;
        if (!prepared.invocation.error.isEmpty()) {
            finish(prepared.invocation.error);
        } else {
            launch(prepared.invocation);
        }
    });
    watcher->setFuture(prepareTests(command_.arguments, std::move(targets)));
}

void TestConsole::launch(const TestInvocation& invocation) {
    RunCommand command = command_;
    command.arguments = invocation.arguments;
    const QString program = command.remote ? command.remote->destination() + QStringLiteral("   ") + command.program
                                           : QDir::toNativeSeparators(command.program);
    output_->appendText(QStringLiteral("%1 %2\n").arg(program, invocation.display));
    phase_ = Phase::Executing;
    process_ = new ConsoleProcess(command, this, directory_);
    connect(process_, &ConsoleProcess::received, output_, &ConsoleOutput::appendBatch);
    connect(process_, &ConsoleProcess::finished, this, &TestConsole::onFinished);
}

void TestConsole::stop() {
    if (process_) {
        stopped_ = true;
        process_->stop();
    } else if (isRunning()) {
        stopped_ = true;
        if (cancel_) {
            cancel_->store(true);
            cancel_.reset();
        }
        if (cancelFilter_) {
            cancelFilter_->store(true);
        }
        batch_->stop();
        finish(tr("Stopped"));
    }
}

void TestConsole::startAgain(const QStringList& targets) {
    if (!command_.remote || !beforeRemote_ || isRunning()) {
        start(targets);
        return;
    }
    beforeRemote_(*command_.remote, [self = QPointer<TestConsole>(this), targets](bool ready) {
        if (self && ready) {
            self->start(targets);
        }
    });
}

void TestConsole::rerun() {
    startAgain({});
}

void TestConsole::rerunFailed() {
    if (!failed_.isEmpty()) {
        startAgain(failed_);
    }
}

void TestConsole::runSelected() {
    const QStringList selected = selectedNodeIds();
    if (!selected.isEmpty()) {
        startAgain(selected);
    }
}

const TestCaseResult* TestConsole::selectedTest() const {
    const QList<QTreeWidgetItem*> selected = tree_->selectedItems();
    const QVariant index = selected.size() == 1 ? selected.first()->data(kTimeColumn, kResultRole) : QVariant();
    return index.isValid() ? &results_.at(index.toInt()) : nullptr;
}

void TestConsole::debugSelected() {
    const TestCaseResult* test = selectedTest();
    if (test == nullptr) {
        return;
    }
    // 節點 id 相對於啟動資料夾；用絕對路徑，不受執行器的根目錄影響 / The node id is relative to the launch folder. An absolute path does not
    // depend on the runner's root.
    RunCommand command = command_;
    command.arguments = singleTestArguments(command.arguments, absolutePath(test->file) + test->nodeId.mid(test->nodeId.indexOf(QStringLiteral("::"))));
    emit debugRequested(command);
}

QList<TestCaseResult> TestConsole::chosenFailures(bool selectedOnly) const {
    const auto nodes = selectedOnly ? selectedNodeIds() : QStringList();
    const QSet<QString> ids(nodes.cbegin(), nodes.cend());
    QList<TestCaseResult> chosen;
    for (const TestCaseResult& result : results_) {
        if (!isProblem(result.outcome)) {
            continue;
        }
        // 選了檔案或類別時含底下的全部 / A selected file or class stands for everything under it.
        if (!selectedOnly || ids.contains(result.nodeId) || ids.contains(result.file)
            || (!result.className.isEmpty() && ids.contains(result.file + QStringLiteral("::")
                                                          + QString(result.className).replace(u'.', QStringLiteral("::"))))) {
            chosen.append(result);
        }
    }
    return chosen;
}

bool TestConsole::canDraft() const {
    const auto module = command_.arguments.indexOf(QStringLiteral("-m"));
    return currentProject_ && !isRunning() && !stopped_ && !command_.remote && command_.nativeArguments.isEmpty()
           && !failed_.isEmpty() && module >= 0 && command_.arguments.value(module + 1) == QStringLiteral("pytest");
}

void TestConsole::addToDraft() {
    if (!canDraft()) {
        return;
    }
    auto chosen = chosenFailures(!tree_->selectedItems().isEmpty());
    chosen.removeIf([](const TestCaseResult& test) { return test.file.isEmpty() || test.name.isEmpty(); });
    if (!chosen.isEmpty()) {
        emit draftRequested(session_, chosen);
    }
}

void TestConsole::sendFailures(bool selectedOnly) {
    if (const QString text = failuresText(chosenFailures(selectedOnly), kMaxSentFailures); !text.isEmpty()) {
        emit sendRequested(QStringLiteral("These tests fail:\n\n") + text + u'\n');
    }
}

void TestConsole::showMenu(const QPoint& position) {
    if (tree_->selectedItems().isEmpty()) {
        return;
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(icon(IconId::Run, IconTone::Success), tr("Run Selected"), this, &TestConsole::runSelected)->setEnabled(!isRunning());
    menu->addAction(icon(IconId::Debug, IconTone::Success), tr("Debug This Test"), this, &TestConsole::debugSelected)->setEnabled(selectedTest() != nullptr);
    menu->addAction(tr("Compare execution order…"), this, [this] {
        if (const auto* test = selectedTest()) emit orderRequested(static_cast<int>(test - results_.constData()));
    })->setEnabled(selectedTest() && SequenceRuns::supports(this));
    menu->addAction(tr("Measure case"), this, [this] {
        if (const auto* test = selectedTest()) {
            emit measureRequested(test->nodeId);
        }
    })->setEnabled(selectedTest() && validTestNode(selectedTest()->nodeId) && !command_.remote && !isRunning());
    menu->addAction(icon(IconId::Terminal), tr("Send to Agent"), this, [this] { sendFailures(true); })->setEnabled(!failed_.isEmpty());
    menu->addAction(icon(IconId::Plus), tr("Add to Handoff Draft"), this, &TestConsole::addToDraft)->setEnabled(canDraft());
    menu->addAction(tr("Go to Source"), this, [this] { activate(tree_->selectedItems().value(0)); });
    menu->popup(tree_->viewport()->mapToGlobal(position));
}

QStringList TestConsole::selectedNodeIds() const {
    // 選了檔案或類別時跑它底下的全部 / Selecting a file or class runs everything under it.
    QStringList ids;
    QSet<QString> seen;
    for (QTreeWidgetItem* item : tree_->selectedItems()) {
        const QString id = item->data(kNameColumn, kResultRole).toString();
        if (!id.isEmpty() && !seen.contains(id)) {
            seen.insert(id);
            ids.append(id);
        }
    }
    return ids;
}

void TestConsole::onFinished(int exitCode, bool crashed, const QString& launchError) {
    launched_ = launchError.isEmpty();
    process_->deleteLater();
    process_ = nullptr;
    if (crashed && (!launchError.isEmpty() || command_.remote || !directory_)) {
        if (!launchError.isEmpty()) output_->appendText(launchError, true);
        finish(tr("Stopped"));
        return;
    }
    exitCode_ = crashed ? -1 : exitCode;
    phase_ = Phase::LoadingReport;
    summary_->setText(tr("Reading results…"));
    cancel_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<TestReport>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel = cancel_, exitCode, crashed] {
        watcher->deleteLater();
        if (cancel->load()) {
            return;
        }
        cancel_.reset();
        const auto report = watcher->result();
        sequence_ = report.sequence;
        if (crashed) {
            if (sequence_.complete()) sequence_.issue = SequenceIssue::Incomplete;
            finish(tr("Stopped"));
        } else if (report.state == TestReport::State::TooLarge) {
            finish(tr("Test report exceeds the preview limit"));
        } else if (report.state == TestReport::State::Invalid) {
            finish(tr("Incomplete or invalid test report"));
        } else if (report.cases.isEmpty()) {
            finish(stopped_ ? tr("Stopped") : tr("No test results (exit code %1)").arg(exitCode));
        } else {
            phase_ = Phase::Displaying;
            results_ = report.cases;
            conditions_ = report.conditions;
            failed_ = report.failed;
            totals_ = report.summary;
            reportText_ = tr("%1 passed, %2 failed, %3 errors, %4 skipped in %5 s")
                              .arg(totals_.passed).arg(totals_.failed).arg(totals_.errors).arg(totals_.skipped)
                              .arg(totals_.seconds, 0, 'f', 2);
            applyFilter();
        }
    });
    std::function<QString(const QString&)> toLocal;
    if (command_.remote) {
        toLocal = [command = command_](const QString& path) { return localOutputPath(command, path); };
    }
    watcher->setFuture(QtConcurrent::run([directory = directory_, cancel = cancel_, command = command_, began = began_, toLocal] {
        const auto path = testReportPath(directory);
        auto report = readTestReport(path, *cancel, command.workingDirectory, toLocal);
        if (!report.cases.isEmpty() && !cancel->load()) {
            report.conditions = readTestConditions(path, command, began, *cancel);
        }
        return report;
    }));
}

void TestConsole::finish(const QString& text) {
    phase_ = Phase::Idle;
    BackgroundTasks::instance().finish(task_);
    task_ = 0;
    directory_.reset();
    summary_->setText(text);
    if (!subset_) {
        lastConfigurationRun_ = tr("%1 at %2 · %3").arg(windowTitle(), began_.toLocalTime().toString(Qt::ISODate),
                                                         stopped_ ? tr("Stopped") : text);
    }
    runAllButton_->setEnabled(true);
    rerunFailedButton_->setEnabled(!failed_.isEmpty());
    sendButton_->setEnabled(!failed_.isEmpty());
    draftButton_->setEnabled(canDraft());
    runSelectedButton_->setEnabled(!results_.isEmpty());
    stopButton_->setEnabled(false);
    emit ended(totals_.passed, totals_.failed + totals_.errors, text);
    emit runningChanged(false);
}

void TestConsole::applyFilter() {
    if (results_.isEmpty()) {
        return;
    }
    filterTimer_->stop();
    batch_->stop();
    if (cancelFilter_) {
        cancelFilter_->store(true);
    }
    cancelFilter_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<QList<int>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel = cancelFilter_] {
        watcher->deleteLater();
        if (!cancel->load()) {
            cancelFilter_.reset();
            visible_ = watcher->result();
            showPage(0);
        }
    });
    watcher->setFuture(QtConcurrent::run([results = results_, text = filter_->text().trimmed(),
                                          passed = showPassed_->isChecked(), errors = errorsOnly_->isChecked(), cancel = cancelFilter_] {
        QList<int> indices;
        for (int i = 0; i < results.size() && !cancel->load(std::memory_order_relaxed); ++i) {
            const auto& result = results.at(i);
            if ((!errors || result.outcome == TestCaseResult::Outcome::Error)
                && (passed || result.outcome != TestCaseResult::Outcome::Passed)
                && (text.isEmpty() || result.nodeId.contains(text, Qt::CaseInsensitive))) {
                indices.append(i);
            }
        }
        return indices;
    }));
}

void TestConsole::showPage(int page) {
    batch_->stop();
    groups_.clear();
    tree_->clear();
    const int pages = std::max(1, (static_cast<int>(visible_.size()) + kPageSize - 1) / kPageSize);
    page_ = std::clamp(page, 0, pages - 1);
    previous_->setEnabled(page_ > 0);
    next_->setEnabled(page_ + 1 < pages);
    pageLabel_->setText(QStringLiteral("%1 / %2").arg(page_ + 1).arg(pages));
    previous_->setVisible(pages > 1);
    next_->setVisible(pages > 1);
    pageLabel_->setVisible(pages > 1);
    inserted_ = page_ * kPageSize;
    batch_->start();
}

void TestConsole::populateBatch() {
    QTreeWidgetItem* root = tree_->invisibleRootItem();
    const int end = std::min((page_ + 1) * kPageSize, static_cast<int>(visible_.size()));
    const int limit = std::min(inserted_ + kBatchSize, end);
    const auto group = [this](QTreeWidgetItem* parent, const QString& name, const QString& id) {
        auto*& item = groups_[id];
        if (!item) {
            item = new QTreeWidgetItem(parent, {name});
            item->setData(kNameColumn, kResultRole, id);
            item->setExpanded(true);
        }
        return item;
    };
    while (inserted_ < limit) {
        const int i = visible_.at(inserted_++);
        const auto& result = results_.at(i);
        QTreeWidgetItem* parent = group(root, result.file, result.file);
        if (!result.className.isEmpty()) {
            const auto classPath = QString(result.className).replace(u'.', QStringLiteral("::"));
            parent = group(parent, result.className, result.file + QStringLiteral("::") + classPath);
        }
        auto* item = new QTreeWidgetItem(parent, {outcomeMark(result.outcome) + u' ' + result.name,
                                                  QStringLiteral("%1 ms").arg(qRound(result.seconds * kMillisecondsPerSecond))});
        item->setData(kNameColumn, kResultRole, result.nodeId);
        item->setData(kTimeColumn, kResultRole, i);
        item->setForeground(kNameColumn, outcomeColour(result.outcome));
        // 有問題的測試，它所在的檔案與類別也標成紅色 / A failing test marks its file and class red as well.
        for (QTreeWidgetItem* up = parent; up != nullptr && isProblem(result.outcome); up = up->parent()) {
            up->setForeground(kNameColumn, outcomeColour(result.outcome));
        }
    }
    if (inserted_ == end) {
        batch_->stop();
        if (phase_ == Phase::Displaying) {
            finish(reportText_);
        }
    }
}

void TestConsole::showDetails() {
    debugButton_->setEnabled(selectedTest() != nullptr);
    const QList<QTreeWidgetItem*> selected = tree_->selectedItems();
    const QVariant index = selected.isEmpty() ? QVariant() : selected.first()->data(kTimeColumn, kResultRole);
    if (!index.isValid()) {
        stack_->setCurrentWidget(output_);
        return;
    }
    const TestCaseResult& result = results_.at(index.toInt());
    QString text = result.nodeId + u'\n';
    text += tr("JUnit #%1 · %2").arg(session_).arg(began_.toLocalTime().toString(Qt::ISODate)) + u'\n';
    if (const auto place = failureLocation(result.details); place && isProblem(result.outcome)) {
        text += tr("Failure at %1:%2").arg(place->first).arg(place->second + 1) + u'\n';
    } else if (result.line >= 0) {
        text += tr("Test definition at %1:%2").arg(result.file).arg(result.line + 1) + u'\n';
    }
    if (!result.message.isEmpty()) {
        text += u'\n' + result.message + u'\n';
    }
    if (!result.details.isEmpty()) {
        text += u'\n' + result.details;
    }
    details_->setPlainText(text);
    stack_->setCurrentWidget(details_);
}

QString TestConsole::absolutePath(const QString& path) const {
    const QString local = localOutputPath(command_, QDir::fromNativeSeparators(path));
    return QDir::cleanPath(QDir(command_.workingDirectory).absoluteFilePath(local));
}

void TestConsole::activate(QTreeWidgetItem* item) {
    const QVariant index = item->data(kTimeColumn, kResultRole);
    if (!index.isValid()) {
        const QString file = item->data(kNameColumn, kResultRole).toString().section(QStringLiteral("::"), 0, 0);
        if (!file.isEmpty()) {
            emit locationActivated(absolutePath(file), 0, 0);
        }
        return;
    }
    const TestCaseResult& result = results_.at(index.toInt());
    // 失敗的測試跳到出錯的那一行，其他跳到測試的定義 / A failure jumps to the failing line, others to the definition.
    if (const auto location = failureLocation(result.details); location && isProblem(result.outcome)) {
        emit locationActivated(absolutePath(location->first), location->second, 0);
        return;
    }
    emit locationActivated(absolutePath(result.file), std::max(0, result.line), 0);
}

TestsPanel::TestsPanel(QWidget* parent)
    : QWidget(parent),
      sequences_(new SequenceRuns(this)),
      handoffBar_(new QWidget(this)),
      rerunHandoffButton_(toolButton(handoffBar_, IconId::Rerun, tr("Rerun Handoff Tests"), tr("Rerun Handoff Tests"))),
      handoffStatus_(new QLabel(handoffBar_)),
      tabs_(new QTabWidget(this)) {
    auto* row = new QHBoxLayout(handoffBar_);
    row->setContentsMargins(toolBarMargins());
    rerunHandoffButton_->setObjectName(QStringLiteral("rerunHandoff"));
    rerunHandoffButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(rerunHandoffButton_, &QToolButton::clicked, this, &TestsPanel::rerunHandoff);
    handoffStatus_->setObjectName(QStringLiteral("handoffStatus"));
    handoffStatus_->setTextFormat(Qt::PlainText);
    handoffStatus_->setWordWrap(true);
    row->addWidget(rerunHandoffButton_);
    auto* cases = toolButton(handoffBar_, IconId::Table, tr("Cases"), tr("Cases"));
    cases->setObjectName(QStringLiteral("handoffCases"));
    cases->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(cases, &QToolButton::clicked, this, &TestsPanel::showCases);
    row->addWidget(cases);
    auto* plan = toolButton(handoffBar_, IconId::Table, tr("Plan reruns"), tr("Plan reruns"));
    connect(plan, &QToolButton::clicked, this, [this] { planReruns({selectedHandoff_}); });
    row->addWidget(plan);
    row->addWidget(handoffStatus_, 1);
    handoffBar_->hide();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(handoffBar_);
    layout->addWidget(tabs_);
    tabs_->setDocumentMode(true);
    tabs_->setTabBarAutoHide(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    addConsole({});
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) {
        QWidget* console = tabs_->widget(index);
        sequences_->closed(static_cast<TestConsole*>(console));
        tabs_->removeTab(index);
        delete console;
        QList<int> closed;
        for (auto it = handoffs_.begin(); it != handoffs_.end(); ++it) {
            if (!it->console && !it->command.program.isEmpty()) {
                it->originalDirectory = it->command.workingDirectory;
                it->command = {};
                it->failures.clear();
                ++it->revision;
                closed.append(it.key());
            }
        }
        handoffs_.removeIf([](QMap<int, Handoff>::iterator item) {
            return !item->console && (item->imported || item->plannerConfiguration);
        });
        refreshHandoff();
        for (int number : closed) {
            emit handoffChanged(number);
        }
        if (tabs_->count() == 0) {
            addConsole({});
        }
        emit runningChanged(isRunning());
    });
}

TestConsole* TestsPanel::addConsole(const QString& title) {
    auto* console = new TestConsole(tabs_, [this](const RemoteHost& host, std::function<void(bool)> done) {
        if (beforeRemote_) {
            beforeRemote_(host, std::move(done));
        } else {
            done(true);
        }
    });
    tabs_->addTab(console, title);
    auto* integration = toolButton(console, IconId::Download, tr("Integration tests"), tr("Integration tests"));
    integration->setObjectName(QStringLiteral("integrationTests"));
    auto* bar = console->draftButton_->parentWidget();
    static_cast<QHBoxLayout*>(bar->layout())->insertWidget(bar->layout()->indexOf(console->draftButton_) + 1, integration);
    connect(integration, &QToolButton::clicked, this, [this, console] { importTests(console); });
    auto* order = toolButton(console, IconId::Table, tr("Compare execution order…"), tr("Compare execution order…"));
    order->setObjectName("sequenceOpen");
    order->setEnabled(false);
    static_cast<QHBoxLayout*>(bar->layout())->insertWidget(bar->layout()->indexOf(integration) + 1, order);
    connect(order, &QToolButton::clicked, this, [this, console] {
        const auto* test = console->selectedTest();
        sequences_->open(console, test ? static_cast<int>(test - console->results_.constData()) : -1);
    });
    connect(console, &TestConsole::orderRequested, this, [this, console](int index) { sequences_->open(console, index); });
    connect(console, &TestConsole::runningChanged, order, [console, order] {
        order->setEnabled(SequenceRuns::supports(console));
    });
    connect(sequences_, &SequenceRuns::projectReset, order, [order] { order->setEnabled(false); });
    connect(console, &TestConsole::locationActivated, this, &TestsPanel::locationActivated);
    connect(console, &TestConsole::debugRequested, this, &TestsPanel::debugRequested);
    connect(console, &TestConsole::measureRequested, this, [this, console](const QString& id) {
        if (handoffSource(console->session_) == console && !resolveTestList({{}, {}, {id}}, console->results_).isEmpty()) {
            mergeTests(console, {id}, console->windowTitle());
            if (handoffs_.value(selectedHandoff_).imported && handoffs_.value(selectedHandoff_).console == console) {
                measureCase(selectedHandoff_, id);
            }
        }
    });
    connect(console, &TestConsole::sendRequested, this, &TestsPanel::sendRequested);
    connect(console, &TestConsole::draftRequested, this, &TestsPanel::draftRequested);
    connect(console, &TestConsole::runningChanged, this, [this, console](bool running) {
        if (running) {
            sequences_->starting(console);
            handoffs_.removeIf([console](QMap<int, Handoff>::iterator it) {
                return it->plannerConfiguration && it->console == console && it->plannerConfiguration != console->configuration_;
            });
        }
        refreshHandoff();
        emit runningChanged(isRunning());
    });
    connect(console, &TestConsole::ended, this, [this, console](int passed, int failed, const QString& summary) {
        rememberFailure(console);
        sequences_->ended(console);
        finishHandoff(*console);
        emit sessionEnded(console->windowTitle(), passed, failed, summary);
        emit sessionSettled(console->session().id);
    });
    return console;
}

void TestsPanel::rememberFailure(const TestConsole* console) {
    if (!console->currentProject_ || console->stopped() || !console->failed()) return;
    for (int i = 0; i < tabs_->count(); ++i) {
        auto* earlier = static_cast<TestConsole*>(tabs_->widget(i));
        if (earlier->session_ < console->session_ && earlier->matches(console->command_))
            earlier->newerFailure_ = qMax(earlier->newerFailure_, console->session_);
    }
}

TestConsole* TestsPanel::handoffSource(int session) const {
    for (int i = 0; i < tabs_->count(); ++i) {
        auto* console = static_cast<TestConsole*>(tabs_->widget(i));
        const auto module = console->command_.arguments.indexOf(QStringLiteral("-m"));
        if (console->session_ == session && console->currentProject_ && !console->isRunning() && !console->stopped_
            && !console->command_.remote && console->command_.nativeArguments.isEmpty() && module >= 0
            && console->command_.arguments.value(module + 1) == QStringLiteral("pytest")
            && !console->results_.isEmpty() && console->exitCode_ == (console->failed_.isEmpty() ? 0 : 1)) {
            return console;
        }
    }
    return nullptr;
}

bool TestsPanel::canHandoff(int session) const {
    return handoffSource(session) != nullptr;
}

void TestsPanel::resetHandoffProject() {
    sequences_->reset();
    if (plan_) {
        plan_->close();
        plan_.clear();
    }
    if (caseDialog_) {
        caseDialog_->close();
    }
    if (transfer_) {
        transfer_->close();
    }
    handoffs_.clear();
    selectedHandoff_ = 0;
    refreshHandoff();
    projectBoundary_ = nextSession();
    for (int i = 0; i < tabs_->count(); ++i) {
        auto* console = static_cast<TestConsole*>(tabs_->widget(i));
        console->currentProject_ = false;
        console->draftButton_->setEnabled(false);
        if (console->phase_ == TestConsole::Phase::Sampling) {
            console->stop();
        }
    }
    for (auto& run : announced_) {
        run.currentProject = false;
    }
}

void TestsPanel::setHandoff(int number, int session, const QStringList& ids) {
    if (!ids.isEmpty()) {
        Handoff handoff;
        handoff.ids = ids;
        handoff.ids.removeDuplicates();
        if (auto* console = handoffSource(session)) {
            if (resolveTestList({{}, {}, handoff.ids}, console->results_).size() == handoff.ids.size()) {
                handoff.console = console;
                handoff.command = console->command_;
                handoff.baseline = console->lastConfigurationRun_;
                const auto initial = observeTargets(handoff.ids, console->results_, session, console->began_);
                for (const auto& id : handoff.ids) {
                    auto observation = initial.targets.value(id);
                    observation.conditions = console->conditions_.value(id);
                    handoff.evidence[id].record(observation, true);
                    handoff.comparisons[id].original = observation;
                }
            }
        }
        handoffs_.insert(number, std::move(handoff));
    }
    selectHandoff(number);
}

void TestsPanel::inheritHandoff(int number, int source, const QStringList& ids) {
    const auto original = handoffs_.constFind(source);
    if (original != handoffs_.cend() && original->console && !ids.isEmpty()) {
        const QSet<QString> selected(ids.cbegin(), ids.cend());
        Handoff handoff;
        for (const auto& test : original->failures) {
            if (selected.contains(test.nodeId)) {
                handoff.ids.append(test.nodeId);
                handoff.evidence.insert(test.nodeId, original->evidence.value(test.nodeId));
            }
        }
        if (!handoff.ids.isEmpty()) {
            handoff.console = original->console;
            handoff.command = original->command;
            handoff.baseline = original->baseline;
            handoffs_.insert(number, std::move(handoff));
        }
    }
    selectHandoff(number);
}

bool TestsPanel::canReassignHandoff(int source, const QStringList& ids) const {
    const auto original = handoffs_.constFind(source);
    return !ids.isEmpty() && original != handoffs_.cend() && original->console && original->console->currentProject_
        && sameLocalCommand(original->command, original->console->command_)
        && std::all_of(ids.cbegin(), ids.cend(), [&](const QString& id) { return original->ids.contains(id); });
}

TestsPanel::Handoff TestsPanel::freshAssignment(const Handoff& original, const QStringList& ids) const {
    Handoff next;
    next.ids = ids;
    next.ids.removeDuplicates();
    next.console = original.console;
    next.command = original.command;
    next.baseline = original.baseline;
    next.originalDirectory = original.originalDirectory;
    const TargetObservation pending;
    for (const auto& id : std::as_const(next.ids)) {
        auto checks = original.environments.value(id);
        for (auto& check : checks) {
            check.assignedAfter = handoffs_.value(check.group).rerun;
        }
        if (!checks.isEmpty()) next.environments.insert(id, checks);
        auto comparison = original.comparisons.value(id);
        comparison.candidate = pending;
        next.comparisons.insert(id, comparison);
    }
    return next;
}

void TestsPanel::reassignHandoff(int number, int source, const QStringList& ids) {
    if (!number || handoffs_.contains(number) || !canReassignHandoff(source, ids)) return;
    handoffs_.insert(number, freshAssignment(handoffs_.value(source), ids));
    selectHandoff(number);
}

int TestsPanel::localHandoff(int source, const QStringList& ids) {
    if (!canReassignHandoff(source, ids)) return 0;
    const int number = --nextIntegration_;
    reassignHandoff(number, source, ids);
    return number;
}

void TestsPanel::restartHandoff(int number, const QStringList& ids) {
    const auto current = handoffs_.find(number);
    if (current == handoffs_.end()) return;
    if (ids.isEmpty()) {
        forgetHandoff(number);
        return;
    }
    auto next = freshAssignment(*current, ids);
    next.revision = current->revision + 1;
    const auto console = current->console;
    const int run = current->rerun;
    *current = std::move(next);
    if (console && console->session_ == run && console->phase_ == TestConsole::Phase::Sampling) console->stop();
    if (selectedHandoff_ == number) refreshHandoff();
    emit handoffChanged(number);
}

int TestsPanel::sessionBoundary() const {
    return lastSession;
}

void TestsPanel::selectHandoff(int number) {
    if (number != selectedHandoff_ && caseDialog_) {
        caseDialog_->close();
        caseDialog_.clear();
    }
    selectedHandoff_ = number;
    refreshHandoff();
    checkHandoff(number, this, [] {});
}

void TestsPanel::forgetHandoff(int number) {
    const auto handoff = handoffs_.take(number);
    if (selectedHandoff_ == number) {
        selectedHandoff_ = 0;
        refreshHandoff();
    }
    if (handoff.console && handoff.console->session_ == handoff.rerun && handoff.console->phase_ == TestConsole::Phase::Sampling) {
        handoff.console->stop();
    }
    if (plan_) {
        emit handoffChanged(number);
    }
}

void TestsPanel::setHandoffChecks(CheckpointQueue* queue, std::function<bool()> unsaved) {
    checkpoints_ = queue;
    unsaved_ = std::move(unsaved);
}

void TestsPanel::sample(QObject* context, std::function<void(const QString&)> ready) {
    if (!checkpoints_ || !checkpoints_->hasProject()) {
        ready({});
        return;
    }
    auto tree = std::make_shared<QString>();
    checkpoints_->run(context, [tree](const CheckpointStore& store, const QString&) {
        if (!store.isValid()) {
            return;
        }
        QString error;
        bool incomplete = false;
        const QString snapshot = snapshotTree(store, &error, &incomplete);
        if (!incomplete && error.isEmpty()) {
            *tree = snapshot;
        }
    }, [guard = QPointer(this), tree, ready = std::move(ready)] {
        if (guard) {
            ready(*tree);
        }
    });
}

void TestsPanel::checkHandoff(int number, QObject* context, std::function<void()> ready) {
    const auto it = handoffs_.constFind(number);
    if (it == handoffs_.cend() || !it->console || it->result.isEmpty()) {
        ready();
        return;
    }
    QPointer<QObject> guard(context ? context : this);
    sample(context, [this, number, rerun = it->rerun, guard, ready = std::move(ready)](const QString& tree) {
        updateSample(number, rerun, false, tree);
        if (guard) {
            ready();
        }
    });
}

void TestsPanel::updateSample(int number, int rerun, bool atEnd, const QString& tree) {
    auto it = handoffs_.find(number);
    if (it == handoffs_.end() || !it->console || it->rerun != rerun) {
        return;
    }
    const QString previous = sampleStatus(*it);
    if (atEnd) {
        it->after = tree;
        if (it->complete && !tree.isEmpty() && tree == it->before && (!unsaved_ || !unsaved_())) {
            for (const auto& id : it->selected) {
                auto& evidence = it->evidence[id];
                evidence.current.tree = tree;
                evidence.confirm();
                auto& pair = it->comparisons[id];
                (it->runningOriginal ? pair.original : pair.candidate) = evidence.current;
            }
        }
    }
    it->latest = tree;
    it->unsaved = unsaved_ && unsaved_();
    if (atEnd || sampleStatus(*it) != previous) {
        if (selectedHandoff_ == number) {
            refreshHandoff();
        }
        emit handoffChanged(number);
    }
}

void TestsPanel::rerunHandoff() {
    runTargets(handoffs_.value(selectedHandoff_).ids);
}

void TestsPanel::runTargets(const QStringList& selected, bool original, int number, bool groupRun) {
    if (!number) {
        number = selectedHandoff_;
    }
    auto it = handoffs_.find(number);
    if (it == handoffs_.end() || !it->console || it->console->isRunning() || selected.isEmpty()
        || (it->plannerConfiguration && it->plannerConfiguration != it->console->configuration_)
        || !sameLocalCommand(it->command, it->console->command_)) {
        return;
    }
    const auto console = it->console;
    console->command_ = it->command;
    console->lastConfigurationRun_ = it->baseline;
    const int rerun = nextSession();
    it->rerun = rerun;
    it->selected = selected;
    it->groupRun = groupRun;
    it->runningOriginal = original;
    const TargetObservation pending;
    for (const auto& id : selected) {
        auto& pair = it->comparisons[id];
        (original ? pair.original : pair.candidate) = pending;
    }
    it->complete = false;
    it->result.clear();
    it->failures.clear();
    it->before.clear();
    it->after.clear();
    it->latest.clear();
    it->unsaved = false;
    tabs_->setCurrentWidget(console);
    console->beginRun(true, rerun, TestConsole::Phase::Sampling);
    emit handoffChanged(number);
    if (!console) {
        return;
    }
    sample(console, [this, console, number, rerun](const QString& tree) {
        auto current = handoffs_.find(number);
        if (current == handoffs_.end() || current->rerun != rerun || console->session_ != rerun || console->phase_ != TestConsole::Phase::Sampling) {
            return;
        }
        current->before = tree;
        auto* watcher = new QFutureWatcher<bool>(console);
        connect(watcher, &QFutureWatcherBase::finished, console, [this, console, number, rerun, watcher] {
            watcher->deleteLater();
            const auto match = handoffs_.constFind(number);
            if (console->session_ != rerun || console->phase_ != TestConsole::Phase::Sampling) {
                return;
            }
            if (!watcher->result() || match == handoffs_.cend() || match->rerun != rerun) {
                console->finish(tr("Invalid integration test list"));
                return;
            }
            console->prepare(match->selected);
        });
        watcher->setFuture(QtConcurrent::run(testFilesInside, integrationRoot(current->command),
                                              current->command.workingDirectory, current->selected));
    });
}

void TestsPanel::finishHandoff(const TestConsole& console) {
    for (auto it = handoffs_.begin(); it != handoffs_.end(); ++it) {
        if (it->console.data() != &console) {
            continue;
        }
        if (it->rerun != console.session_) {
            if (!console.subset_ && sameLocalCommand(it->command, console.command_)) {
                it->baseline = console.lastConfigurationRun_;
            }
            continue;
        }
        const int number = it.key();
        const int rerun = it->rerun;
        recordTargets(*it);
        it->result = tr("%1 · %2").arg(console.began_.toLocalTime().toString(Qt::ISODate), targetResult(*it));
        if (it->selected.size() != it->ids.size()) {
            it->result = tr("%1 of %2 selected · %3").arg(it->selected.size()).arg(it->ids.size()).arg(it->result);
        }
        if (!console.stopped_ && console.exitCode_ >= 0) {
            sample(this, [this, number, rerun](const QString& tree) { updateSample(number, rerun, true, tree); });
        }
        emit handoffChanged(number);
        break;
    }
}

QString TestsPanel::targetResult(Handoff& handoff) const {
    const auto& console = *handoff.console;
    if (console.stopped_) {
        return tr("Handoff tests cancelled");
    }
    const int code = console.exitCode_;
    if (code < 0) {
        return tr("Handoff test process failed");
    }
    if (code == 4) {
        return tr("Target not found or invalid pytest arguments");
    }
    if (code == 5) {
        return tr("No tests collected");
    }
    if (console.results_.isEmpty()) {
        return tr("Missing or incomplete test report");
    }
    const auto match = matchTestTargets(handoff.selected, console.results_);
    const auto totals = tr("Handoff tests: %1 passed, %2 failed, %3 skipped").arg(match.passed).arg(match.failed).arg(match.skipped)
                        + (match.errors ? tr(" · %1 execution errors").arg(match.errors) : QString());
    if (match.missing || match.extra) {
        return totals + tr(" · %1 not found, %2 unexpected results").arg(match.missing).arg(match.extra);
    }
    if (code != 0 && (code != 1 || (!match.failed && !match.errors))) {
        return tr("Handoff tests exited with code %1").arg(code);
    }
    if (match.failed || match.errors || match.skipped) {
        for (auto result : console.results_) {
            if (isProblem(result.outcome)) {
                result.details.clear();
                handoff.failures.append(std::move(result));
            }
        }
        return totals;
    }
    return tr("Handoff tests: %1/%2 passed").arg(match.passed).arg(handoff.selected.size());
}

QString TestsPanel::sampleStatus(const Handoff& handoff) const {
    if (handoff.unsaved) {
        return tr("Unsaved changes · unable to verify");
    }
    if (handoff.before.isEmpty() || handoff.after.isEmpty() || handoff.latest.isEmpty()) {
        return tr("Unable to verify saved files");
    }
    return handoff.before == handoff.after && handoff.after == handoff.latest ? tr("Samples match") : tr("Files changed · rerun to verify");
}

QString TestsPanel::handoffSummary(int number) const {
    const auto it = handoffs_.constFind(number);
    if (it == handoffs_.cend() || !it->console || it->result.isEmpty()) {
        return {};
    }
    const QString text = it->console->session_ == it->rerun ? it->result : tr("Previous result · %1").arg(it->result);
    return tr("%1 · %2").arg(text, sampleStatus(*it));
}

QList<TestCaseResult> TestsPanel::handoffFailures(int number) const {
    const auto it = handoffs_.constFind(number);
    return it == handoffs_.cend() || !it->console ? QList<TestCaseResult>{} : it->failures;
}

void TestsPanel::refreshHandoff() {
    const auto it = handoffs_.constFind(selectedHandoff_);
    if (caseDialog_ && (it == handoffs_.cend() || !it->console)) {
        caseDialog_->close();
    }
    handoffBar_->setVisible(it != handoffs_.cend());
    if (it == handoffs_.cend()) {
        rerunHandoffButton_->setEnabled(false);
        handoffStatus_->clear();
        return;
    }
    rerunHandoffButton_->setEnabled(it->console && !it->console->isRunning()
                                    && sameLocalCommand(it->command, it->console->command_));
    QString status = handoffSummary(selectedHandoff_);
    if (!it->console) {
        status = tr("Original test session closed or unavailable");
    } else if (status.isEmpty()) {
        status = it->console->session_ == it->rerun ? tr("Running handoff tests…") : tr("%1 handoff tests awaiting verification").arg(it->ids.size());
    }
    if (it->imported && it->console) {
        handoffStatus_->setText(tr("%1 · %2").arg(integrationLabel(*it->console), status));
    } else {
        handoffStatus_->setText(tr("#%1 · %2\nOriginal configuration: %3").arg(selectedHandoff_).arg(status, it->baseline));
    }
    if (caseDialog_) {
        fillCases();
    }
}

void TestsPanel::setBeforeRemoteRun(BeforeRemoteRun beforeRemote) {
    beforeRemote_ = std::move(beforeRemote);
}

int TestsPanel::announce(const QString& title) {
    const int id = nextSession();
    announced_.insert(id, {id, title, TestSession::State::Preparing, {}, {}, {}, {}, false});
    while (announced_.size() > kMaxAnnounced) {
        announced_.erase(announced_.begin());
    }
    return id;
}

void TestsPanel::abandon(int session, const QString& reason) {
    const auto it = announced_.find(session);
    if (it != announced_.end() && it->state == TestSession::State::Preparing) {
        it->state = TestSession::State::Finished;
        it->summary = reason;
        emit sessionSettled(session);
    }
}

std::optional<TestSession> TestsPanel::session(int id) const {
    std::optional<TestSession> found;
    if (!announced_.isEmpty()) {
        const auto it = id > 0 ? announced_.constFind(id) : std::prev(announced_.cend());
        found = it != announced_.cend() ? std::optional(*it) : std::nullopt;
    }
    for (int i = 0; i < tabs_->count(); ++i) {
        const TestSession session = static_cast<TestConsole*>(tabs_->widget(i))->session();
        if (session.id > 0 && (session.id == id || (id == 0 && (!found || session.id > found->id)))) {
            found = session;
        }
    }
    return found;
}

TestConsole* TestsPanel::consoleForSession(int session) const {
    if (session <= 0 || session < projectBoundary_) return nullptr;
    for (int i = 0; i < tabs_->count(); ++i) {
        auto* console = static_cast<TestConsole*>(tabs_->widget(i));
        if (console->currentProject_ && console->session_ == session) return console;
    }
    return nullptr;
}

bool TestsPanel::showSession(int session) {
    auto* console = consoleForSession(session);
    if (!console) return false;
    tabs_->setCurrentWidget(console);
    return true;
}

void TestsPanel::run(const QString& title, const RunCommand& command, int session) {
    if (session > 0 && session < projectBoundary_) {
        abandon(session, tr("Original test session closed or unavailable"));
        return;
    }
    const QString name = title.isEmpty() ? command.program : title;
    TestConsole* console = nullptr;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (tabs_->tabText(i) == name || tabs_->tabText(i).isEmpty()) {
            console = static_cast<TestConsole*>(tabs_->widget(i));
            tabs_->setTabText(i, name);
            break;
        }
    }
    if (!console) {
        console = addConsole(name);
    }
    tabs_->setCurrentWidget(console);
    console->setWindowTitle(name);
    if (session > 0 && console->isRunning()) {
        abandon(session, tr("The same tests are already running"));
        return;
    }
    announced_.remove(session);
    console->run(command, session);
}

QStringList TestsPanel::runningTitles() const {
    QStringList titles;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (static_cast<TestConsole*>(tabs_->widget(i))->isRunning()) {
            titles.append(tabs_->tabText(i));
        }
    }
    return titles;
}

bool TestsPanel::isRunning() const {
    return !runningTitles().isEmpty();
}

void TestsPanel::stopTitled(const QString& title) {
    for (int i = 0; i < tabs_->count(); ++i) {
        if (tabs_->tabText(i) == title) {
            static_cast<TestConsole*>(tabs_->widget(i))->stop();
            return;
        }
    }
}

void TestsPanel::stop() {
    for (const QString& title : runningTitles()) {
        stopTitled(title);
    }
}

void TestsPanel::rerun() {
    if (auto* console = qobject_cast<TestConsole*>(tabs_->currentWidget())) {
        console->rerun();
    }
}

}  // namespace je
