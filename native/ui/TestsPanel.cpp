#include "ui/TestsPanel.h"

#include "core/ProcessCleanup.h"
#include "ui/UiMetrics.h"

#include "ui/Theme.h"

#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>

namespace je {

namespace {

constexpr int kResultRole = Qt::UserRole + 1;
constexpr int kNameColumn = 0;
constexpr int kTimeColumn = 1;
constexpr int kNameColumnWidth = 420;
constexpr int kMillisecondsPerSecond = 1000;
constexpr char kResultFile[] = "results.xml";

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

QToolButton* toolButton(QWidget* parent, const QString& text, const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    button->setAutoRaise(true);
    return button;
}

bool isProblem(TestCaseResult::Outcome outcome) {
    return outcome == TestCaseResult::Outcome::Failed || outcome == TestCaseResult::Outcome::Error;
}

}  // namespace

TestsPanel::TestsPanel(QWidget* parent)
    : QWidget(parent),
      runAllButton_(toolButton(this, tr("Run All"), tr("Run every test of the last run again"))),
      rerunFailedButton_(toolButton(this, tr("Rerun Failed"), tr("Run only the tests that failed"))),
      runSelectedButton_(toolButton(this, tr("Run Selected"), tr("Run the selected tests"))),
      stopButton_(toolButton(this, tr("Stop"), tr("Stop the test run"))),
      filter_(new QLineEdit(this)),
      showPassed_(new QCheckBox(tr("Show passed"), this)),
      summary_(new QLabel(this)),
      tree_(new QTreeWidget(this)),
      details_(new QPlainTextEdit(this)) {
    tree_->setHeaderLabels({tr("Test"), tr("Time")});
    tree_->header()->resizeSection(kNameColumn, scaled(kNameColumnWidth));
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    details_->setReadOnly(true);
    details_->setFont(editorFont());
    details_->setMaximumBlockCount(kMaxOutputLines);
    details_->setLineWrapMode(QPlainTextEdit::NoWrap);
    auto* splitter = new QSplitter(this);
    splitter->addWidget(tree_);
    splitter->addWidget(details_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createToolbar());
    layout->addWidget(splitter, 1);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &TestsPanel::showDetails);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, &TestsPanel::activate);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] { details_->setFont(editorFont()); });
}

TestsPanel::~TestsPanel() {
    retireProcess(process_, this);
}

QWidget* TestsPanel::createToolbar() {
    auto* bar = new QWidget(this);
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(4, 2, 4, 2);
    for (QToolButton* button : {runAllButton_, rerunFailedButton_, runSelectedButton_, stopButton_}) {
        layout->addWidget(button);
        button->setEnabled(false);
    }
    filter_->setPlaceholderText(tr("Filter tests"));
    filter_->setClearButtonEnabled(true);
    layout->addWidget(filter_, 1);
    layout->addWidget(showPassed_);
    layout->addWidget(summary_);
    showPassed_->setChecked(true);
    connect(runAllButton_, &QToolButton::clicked, this, [this] { start(command_.arguments); });
    connect(rerunFailedButton_, &QToolButton::clicked, this, &TestsPanel::rerunFailed);
    connect(runSelectedButton_, &QToolButton::clicked, this, &TestsPanel::runSelected);
    connect(stopButton_, &QToolButton::clicked, this, &TestsPanel::stop);
    connect(filter_, &QLineEdit::textChanged, this, &TestsPanel::applyFilter);
    connect(showPassed_, &QCheckBox::toggled, this, &TestsPanel::applyFilter);
    return bar;
}

bool TestsPanel::isRunning() const {
    return process_ != nullptr && process_->state() != QProcess::NotRunning;
}

void TestsPanel::run(const QString& title, const RunCommand& command) {
    if (isRunning()) {
        return;
    }
    title_ = title;
    command_ = command;
    start(command.arguments);
}

void TestsPanel::start(const QStringList& pytestArguments) {
    if (isRunning() || command_.program.isEmpty()) {
        return;
    }
    if (!directory_) {
        directory_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/jeditor-tests-XXXXXX"));
    }
    const QString resultPath = directory_->filePath(QLatin1StringView(kResultFile));
    QFile::remove(resultPath);
    output_.clear();
    details_->clear();
    summary_->setText(tr("Running…"));
    process_ = new QProcess(this);
    process_->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment environment = command_.environment;
    environment.insert("PYTHONUNBUFFERED", "1");
    environment.insert("PYTHONIOENCODING", "utf-8");
    process_->setProcessEnvironment(environment);
    process_->setWorkingDirectory(command_.workingDirectory);
    decoder_ = QStringDecoder(QStringDecoder::Utf8);
    connect(process_, &QProcess::readyReadStandardOutput, this,
            [this] { appendOutput(decoder_.decode(process_->readAllStandardOutput())); });
    connect(process_, &QProcess::finished, this, &TestsPanel::onFinished);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            appendOutput(process_->errorString());
            onFinished(-1, QProcess::CrashExit);
        }
    });
    const QStringList arguments = pytestArguments + junitArguments(resultPath);
    appendOutput(QStringLiteral("%1 %2\n").arg(QDir::toNativeSeparators(command_.program), arguments.join(u' ')));
    process_->start(command_.program, arguments);
    if (!process_) {
        return;
    }
    for (QToolButton* button : {runAllButton_, rerunFailedButton_, runSelectedButton_}) {
        button->setEnabled(false);
    }
    stopButton_->setEnabled(true);
    emit runningChanged(true);
}

void TestsPanel::stop() {
    if (isRunning()) {
        process_->kill();
    }
}

void TestsPanel::rerun() {
    start(command_.arguments);
}

void TestsPanel::rerunFailed() {
    QStringList failed;
    for (const TestCaseResult& result : std::as_const(results_)) {
        if (isProblem(result.outcome)) {
            failed.append(result.nodeId);
        }
    }
    if (!failed.isEmpty()) {
        start(pytestPrefix(command_.arguments) + failed);
    }
}

void TestsPanel::runSelected() {
    const QStringList selected = selectedNodeIds();
    if (!selected.isEmpty()) {
        start(pytestPrefix(command_.arguments) + selected);
    }
}

QStringList TestsPanel::selectedNodeIds() const {
    // 選了檔案或類別時跑它底下的全部 / Selecting a file or class runs everything under it.
    QStringList ids;
    for (QTreeWidgetItem* item : tree_->selectedItems()) {
        const QString id = item->data(kNameColumn, kResultRole).toString();
        if (!id.isEmpty() && !ids.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

void TestsPanel::appendOutput(const QString& text) {
    output_ += text;
    if (tree_->selectedItems().isEmpty()) {
        details_->moveCursor(QTextCursor::End);
        details_->insertPlainText(text);
    }
}

void TestsPanel::onFinished(int exitCode, QProcess::ExitStatus status) {
    process_->deleteLater();
    process_ = nullptr;
    QFile file(directory_->filePath(QLatin1StringView(kResultFile)));
    results_ = file.open(QIODevice::ReadOnly) ? parseJUnitXml(file.readAll()) : QList<TestCaseResult>();
    populate();
    const TestRunSummary summary = summarize(results_);
    QString text = tr("%1 passed, %2 failed, %3 errors, %4 skipped in %5 s")
                       .arg(summary.passed)
                       .arg(summary.failed)
                       .arg(summary.errors)
                       .arg(summary.skipped)
                       .arg(summary.seconds, 0, 'f', 2);
    if (results_.isEmpty()) {
        text = status == QProcess::CrashExit ? tr("Stopped") : tr("No test results (exit code %1)").arg(exitCode);
    }
    summary_->setText(text);
    runAllButton_->setEnabled(true);
    rerunFailedButton_->setEnabled(summary.failed + summary.errors > 0);
    runSelectedButton_->setEnabled(!results_.isEmpty());
    stopButton_->setEnabled(false);
    emit runningChanged(false);
}

QTreeWidgetItem* TestsPanel::groupItem(QTreeWidgetItem* parent, const QString& text) {
    for (int i = 0; i < parent->childCount(); ++i) {
        if (parent->child(i)->text(kNameColumn) == text) {
            return parent->child(i);
        }
    }
    return new QTreeWidgetItem(parent, {text});
}

void TestsPanel::populate() {
    tree_->clear();
    QTreeWidgetItem* root = tree_->invisibleRootItem();
    for (int i = 0; i < results_.size(); ++i) {
        const TestCaseResult& result = results_[i];
        QTreeWidgetItem* parent = groupItem(root, result.file);
        parent->setData(kNameColumn, kResultRole, result.file);
        if (!result.className.isEmpty()) {
            parent = groupItem(parent, result.className);
            parent->setData(kNameColumn, kResultRole, result.file + QStringLiteral("::") + result.className);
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
    tree_->expandAll();
    applyFilter();
}

void TestsPanel::applyFilter() {
    const QString text = filter_->text().trimmed();
    const bool passed = showPassed_->isChecked();
    // 由下往上：測試依條件顯示，群組在有任何可見子項時顯示
    // Bottom up: tests show by the conditions; groups show when any child is visible.
    std::function<bool(QTreeWidgetItem*)> visit = [&](QTreeWidgetItem* item) {
        const QVariant index = item->data(kTimeColumn, kResultRole);
        bool visible = false;
        if (index.isValid()) {
            const TestCaseResult& result = results_[index.toInt()];
            visible = (passed || result.outcome != TestCaseResult::Outcome::Passed)
                      && (text.isEmpty() || result.nodeId.contains(text, Qt::CaseInsensitive));
        } else {
            for (int i = 0; i < item->childCount(); ++i) {
                visible = visit(item->child(i)) || visible;
            }
        }
        item->setHidden(!visible);
        return visible;
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        visit(tree_->topLevelItem(i));
    }
}

void TestsPanel::showDetails() {
    const QList<QTreeWidgetItem*> selected = tree_->selectedItems();
    const QVariant index = selected.isEmpty() ? QVariant() : selected.first()->data(kTimeColumn, kResultRole);
    if (!index.isValid()) {
        details_->setPlainText(output_);
        return;
    }
    const TestCaseResult& result = results_[index.toInt()];
    QString text = result.nodeId + u'\n';
    if (!result.message.isEmpty()) {
        text += u'\n' + result.message + u'\n';
    }
    if (!result.details.isEmpty()) {
        text += u'\n' + result.details;
    }
    details_->setPlainText(text);
}

QString TestsPanel::absolutePath(const QString& path) const {
    return QDir::isAbsolutePath(path) ? path : QDir(command_.workingDirectory).filePath(path);
}

void TestsPanel::activate(QTreeWidgetItem* item) {
    const QVariant index = item->data(kTimeColumn, kResultRole);
    if (!index.isValid()) {
        const QString file = item->data(kNameColumn, kResultRole).toString().section(QStringLiteral("::"), 0, 0);
        if (!file.isEmpty()) {
            emit locationActivated(absolutePath(file), 0, 0);
        }
        return;
    }
    const TestCaseResult& result = results_[index.toInt()];
    // 失敗的測試跳到出錯的那一行，其他跳到測試的定義 / A failure jumps to the failing line, others to the definition.
    if (const auto location = failureLocation(result.details); location && isProblem(result.outcome)) {
        emit locationActivated(absolutePath(location->first), location->second, 0);
        return;
    }
    emit locationActivated(absolutePath(result.file), std::max(0, result.line), 0);
}

}  // namespace je
