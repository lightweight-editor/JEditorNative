#include "ui/AgentWorkflows.h"

#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowChoices.h"
#include "ui/WorkflowShareDialog.h"
#include "ui/WorkflowShelf.h"

#include <QAction>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kCompactWidth = 700;
constexpr int kCompactHeight = 570;

// macOS 的樹狀清單預設用 Return 編輯，步驟清單則一律開啟詳情。
// Return can start inline editing in a macOS tree. The step list always opens details.
class StepList final : public QTreeWidget {
protected:
    void keyPressEvent(QKeyEvent* event) override {
        const bool activate = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (activate && !(event->modifiers() & ~Qt::KeypadModifier) && currentItem()) {
            event->accept();
            if (!event->isAutoRepeat()) emit itemActivated(currentItem(), currentColumn());
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }
};

void setView(QPlainTextEdit* view, const QString& text, bool retain) {
    if (view->toPlainText() == text) return;
    const auto y = retain ? view->verticalScrollBar()->value() : 0;
    view->setPlainText(text);
    view->verticalScrollBar()->setValue(y);
}

}  // namespace

AgentWorkflows::AgentWorkflows(QString project, QString config, AgentHandoffDialog* handoff, TestsPanel* tests,
                               WorkflowChecks::Context context, QWidget* parent)
    : QDialog(parent), project_(std::move(project)), config_(std::move(config)), handoff_(handoff),
      session_(new WorkflowSession(config_, project_, this)), link_(new WorkflowLink(handoff_, this)),
      checks_(new WorkflowChecks(tests, std::move(context), this)) {
    setObjectName("agentWorkflows");
    setWindowTitle(tr("Agent Workflows"));
    auto* layout = new QVBoxLayout(this);
    auto* path = workflowLabel(project_);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    path->setToolTip(Qt::convertFromPlainText(project_));
    path->setMaximumHeight(fontMetrics().lineSpacing() * 2);
    layout->addWidget(path);
    tabs_ = new QTabWidget;
    tabs_->setObjectName("workflowTabs");
    layout->addWidget(tabs_, 1);
    shelf_ = new WorkflowShelf(tabs_, project_, config_);
    page_ = new QWidget;
    tabs_->addTab(page_, tr("&Current run"));
    tabs_->setTabEnabled(2, false);
    auto* page = new QVBoxLayout(page_);
    createBoard(page);
    createActions(page);
    layoutDetails(false);
    status_ = workflowLabel();
    status_->setObjectName("workflowStatus");
    status_->setMaximumHeight(fontMetrics().lineSpacing() * 4);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status_);
    connectSession();
    connectChecks();
    connect(shelf_, &WorkflowShelf::notice, this, &AgentWorkflows::notice);
    connect(shelf_, &WorkflowShelf::useRequested, this, &AgentWorkflows::preview);
    connect(shelf_, &WorkflowShelf::openRequested, this, &AgentWorkflows::openRun);
    connect(shelf_, &WorkflowShelf::draftRequested, this, [this] { shelf_->fromDraft(link_->suggestedTemplate()); });
    connect(shelf_, &WorkflowShelf::restored, this, &AgentWorkflows::restore);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int i) {
        if (i != 2) revoke();
        if (i == 1) shelf_->refresh();
    });
    resize(820, 700);
}

void AgentWorkflows::createBoard(QVBoxLayout* layout) {
    heading_ = workflowLabel();
    heading_->setObjectName("workflowRunHeading");
    layout->addWidget(heading_);
    rows_ = new StepList;
    rows_->setObjectName("workflowSteps");
    rows_->setAccessibleName(tr("Workflow steps"));
    rows_->setHeaderLabels({tr("Step"), tr("Next action"), tr("Owner or check")});
    rows_->setRootIsDecorated(false);
    rows_->setUniformRowHeights(true);
    rows_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    rows_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    rows_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    rows_->header()->setStretchLastSection(false);
    rows_->setColumnWidth(0, fontMetrics().horizontalAdvance("workflow-review-task"));
    layout->addWidget(rows_, 2);
    details_ = new QTabWidget;
    details_->setObjectName("workflowDetails");
    info_ = workflowText("workflowStepDetails");
    log_ = workflowText("workflowAttempts");
    details_->addTab(info_, tr("&Requirements"));
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(checks_);
    details_->addTab(scroll, tr("Local &checks"));
    details_->addTab(log_, tr("A&ttempts"));
    layout->addWidget(details_, 3);
    connect(rows_, &QTreeWidget::currentItemChanged, this, [this] { updateRow(); });
    connect(rows_, &QTreeWidget::itemActivated, this, [this] {
        layoutDetails(true);
        details_->setCurrentIndex(current() && current()->check() ? 1 : 0);
        details_->currentWidget()->setFocus();
    });
    auto* back = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), this);
    connect(back, &QShortcut::activated, this, [this] {
        if (tabs_->currentWidget() == page_) layoutDetails(false);
    });
}

void AgentWorkflows::createActions(QVBoxLayout* layout) {
    auto* row = new QHBoxLayout;
    back_ = workflowButton(tr("&Details"), "workflowDetailsButton");
    ready_ = workflowButton(tr("&Start"), "workflowPrimary");
    refresh_ = workflowButton(tr("&Recheck"), "workflowResample");
    auto* actions = workflowButton(tr("&Actions"), "workflowMore");
    auto* menu = new QMenu(actions);
    bindActions(menu);
    actions->setMenu(menu);
    for (auto* button : {back_, ready_, refresh_, actions}) row->addWidget(button);
    layout->addLayout(row);
    accept_ = workflowButton(tr("&Accept this version…"), "workflowAccept");
    layout->addWidget(accept_);
    connect(ready_, &QPushButton::clicked, this, &AgentWorkflows::primary);
    connect(accept_, &QPushButton::clicked, this, &AgentWorkflows::acceptRun);
    connect(refresh_, &QPushButton::clicked, this, [this] { refresh(); });
    connect(back_, &QPushButton::clicked, this, [this] { layoutDetails(!detailsOpen_); });
    auto* refresh = new QShortcut(QKeySequence::Refresh, this);
    connect(refresh, &QShortcut::activated, this, [this] {
        if (tabs_->currentWidget() == page_) refresh_->click();
        else shelf_->refresh();
    });
}

void AgentWorkflows::bindActions(QMenu* menu) {
    using C = Command;
    const auto add = [&](C cmd, const char* name, const QString& text, auto fn) {
        auto* action = menu->addAction(text, this, fn);
        action->setObjectName(QLatin1StringView(name));
        commands_.insert(cmd, action);
    };
    add(C::Stage, "workflowStage", tr("Prepare assignments…"), [this] { preparePhase(); });
    add(C::WorkPlan, "workflowPlan", tr("Work plan and reassignment…"), [this] { link_->openPlan(selected()); });
    add(C::FinishStage, "workflowFinishStage", tr("Finish this stage…"), &AgentWorkflows::finishStage);
    add(C::TakeOver, "workflowTake", tr("Take over locally…"), [this] { takeOver(selected()); });
    add(C::Return, "workflowReturn", tr("Request changes…"), [this] { returnStep(selected()); });
    add(C::Review, "workflowReview", tr("Review the receipt…"), [this] { link_->review(selected(), false); });
    add(C::Tests, "workflowTests", tr("Show test report"), [this] { hide(); emit showTestsRequested(); });
    add(C::Integrate, "workflowIntegration", tr("Check integration…"), [this] { link_->checkIntegration(); });
    menu->addSeparator();
    add(C::Share, "workflowPacket", tr("Share handoff draft…"), &AgentWorkflows::sendPacket);
    add(C::Reply, "workflowReply", tr("Match a reply file…"), &AgentWorkflows::readReply);
    add(C::Resolve, "workflowResolve", tr("Compare replies…"), &AgentWorkflows::resolveReplies);
    add(C::ShowTransfer, "workflowTransfer", tr("Handoff files and replies…"), &AgentWorkflows::openHandoff);
    add(C::Mcp, "workflowShare", tr("Share over MCP…"), &AgentWorkflows::shareStep);
    add(C::Agents, "workflowAgents", tr("Find an agent"), [this] { hide(); emit agentsRequested(); });
    add(C::Trees, "workflowWorktrees", tr("Compare worktrees…"), [this] { hide(); emit worktreesRequested(); });
    menu->addSeparator();
    add(C::Edit, "workflowRevision", tr("Edit as a new version…"), [this] { shelf_->edit(original_); });
    add(C::Copy, "workflowCopy", tr("Make a template from selected steps…"), [this] { shelf_->copy(original_); });
    add(C::Export, "workflowExport", tr("Export template JSON…"), [this] { shelf_->share(original_); });
    add(C::Recover, "workflowRecover", tr("Check uncertain action…"), &AgentWorkflows::recover);
    add(C::Locate, "workflowLocate", tr("Locate original version…"), [this] { shelf_->locate(run().workflow, run().digest); });
    add(C::Pause, "workflowPause", tr("Pause"), &AgentWorkflows::togglePause);
    add(C::Cancel, "workflowCancel", tr("Cancel run…"), &AgentWorkflows::cancelRun);
    add(C::Retry, "workflowRetry", tr("Retry saving the result"), [this] { session_->retry(); });
    add(C::Release, "workflowRelease", tr("Close this run"), &AgentWorkflows::release);
    add(C::Remove, "workflowRemove", tr("Delete progress…"), &AgentWorkflows::removeRun);
}

void AgentWorkflows::display(const QString& step) {
    if (closing_) return;
    if (!isVisible()) {
        shelf_->refresh();
        show();
    }
    if (!step.isEmpty() && plan_.find(step)) {
        tabs_->setCurrentWidget(page_);
        select(step);
    }
    if (tabs_->currentWidget() == page_ && !busy() && !previewing() && !plan_.steps.isEmpty()) refresh();
    raise();
}

void AgentWorkflows::notice(const QString& text) {
    status_->setText(text);
    status_->setToolTip(Qt::convertFromPlainText(text));
    status_->setAccessibleName(text);
}

void AgentWorkflows::openIssue(const QString& key) {
    if (key.section('/', 1, 1) != run().id) return;
    const auto id = key.section('/', 2);
    if (plan_.find(id)) display(id);
}

void AgentWorkflows::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    const bool compact = width() < kCompactWidth || height() < kCompactHeight;
    if (compact_ == compact) return;
    compact_ = compact;
    layoutDetails(detailsOpen_);
}

void AgentWorkflows::layoutDetails(bool details) {
    detailsOpen_ = details;
    rows_->setColumnHidden(2, compact_);
    back_->setVisible(compact_);
    back_->setText(details ? tr("&Back") : tr("&Details"));
    rows_->setVisible(!compact_ || !details);
    details_->setVisible(!compact_ || details);
    if (compact_) {
        if (details) details_->setFocus();
        else rows_->setFocus();
    }
}

QString AgentWorkflows::selected() const {
    const auto* row = rows_->currentItem();
    return row ? row->data(0, Qt::UserRole).toString() : QString();
}

const WorkflowStep* AgentWorkflows::current() const {
    return plan_.find(selected());
}

void AgentWorkflows::select(const QString& step) {
    for (int i = 0; i < rows_->topLevelItemCount(); ++i) {
        auto* row = rows_->topLevelItem(i);
        if (row->data(0, Qt::UserRole) == step) {
            rows_->setCurrentItem(row);
            return;
        }
    }
}

void AgentWorkflows::fillRows() {
    const QSignalBlocker guard(rows_);
    rows_->clear();
    for (const auto& step : plan_.steps) {
        auto* row = new QTreeWidgetItem(rows_, {step.id});
        row->setData(0, Qt::UserRole, step.id);
        row->setToolTip(0, Qt::convertFromPlainText(step.goal));
    }
    rows_->setCurrentItem(rows_->topLevelItem(0));
}

void AgentWorkflows::render() {
    if (closing_) return;
    const auto version = workflowVersion(run().id.isEmpty() ? workflowDigest(original_) : run().digest);
    QString heading = original_.name.isEmpty() ? run().workflow : original_.name;
    heading += QStringLiteral(" · ") + version;
    if (previewing()) heading += QStringLiteral(" · ") + tr("Preview only");
    if (!run().id.isEmpty()) {
        heading += QStringLiteral(" · ") + workflowStatusName(run().status) + QStringLiteral(" · ") + run().id.left(8);
        if (!session_->writable()) heading += QStringLiteral(" · ") + tr("Read-only");
    }
    heading_->setText(heading);
    for (int i = 0; i < rows_->topLevelItemCount(); ++i) {
        auto* row = rows_->topLevelItem(i);
        const auto& step = plan_.steps.at(i);
        const auto info = reasons(step);
        row->setText(1, info.isEmpty() ? workflowStateName(board_.rows.value(step.id).state) : info.first());
        row->setToolTip(1, Qt::convertFromPlainText(info.join('\n')));
        const auto owners = evidence_.value(step.id).owners;
        row->setText(2, owners.isEmpty() ? workflowRole(step) : owners.join(", "));
    }
    updateRow();
    emit changed();
}

void AgentWorkflows::updateRow() {
    const auto* step = current();
    const auto id = selected();
    const bool keep = lastStep_ == id;
    if (!keep) {
        revoke();
        lastStep_ = id;
    }
    if (step) {
        const auto row = board_.rows.value(id);
        const bool checking = checks_->busy() && row.state == State::Pending;
        checks_->selectStep(id, row.ready() || checking, editable() && (!run().pending() || checking));
        setView(info_, details(*step), keep);
        setView(log_, attempts(id), keep);
        details_->setTabEnabled(1, step->check());
        if (!keep) details_->setCurrentIndex(step->check() ? 1 : 0);
    } else {
        info_->setPlainText(tr("Locate the original template to continue. Only the exact version can reopen this run."));
        log_->setPlainText(attempts({}));
        details_->setTabEnabled(1, false);
    }
    refreshCommands();
}

}  // namespace je
