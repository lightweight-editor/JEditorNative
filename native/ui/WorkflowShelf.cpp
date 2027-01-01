#include "ui/WorkflowShelf.h"

#include "core/WorkflowTask.h"
#include "ui/WorkflowChoices.h"
#include "ui/WorkflowEditor.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

using Plan = WorkflowDefinition;

struct Index {
    QList<WorkflowTemplate> templates;
    QList<WorkflowListing> runs;
};

struct History {
    WorkflowRead read;
    QList<WorkflowTemplate> versions;
    WorkflowImportNotes notes;
};

struct LocalVersions {
    WorkflowTemplate current;
    WorkflowRead local;
    WorkflowRead base;
};

QString filters() {
    return WorkflowShelf::tr("Workflows (*.json *.yml *.yaml)");
}

QString timestamp(const QDateTime& time) {
    return time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

}  // namespace

WorkflowShelf::WorkflowShelf(QTabWidget* tabs, QString project, QString config)
    : QObject(tabs), tabs_(tabs), project_(std::move(project)), library_{std::move(config)} {
    templatesPage_ = new QWidget;
    runsPage_ = new QWidget;
    tabs->addTab(templatesPage_, tr("&Templates"));
    tabs->addTab(runsPage_, tr("&History"));
    createTemplates(new QVBoxLayout(templatesPage_));
    createRuns(new QVBoxLayout(runsPage_));
}

void WorkflowShelf::createTemplates(QVBoxLayout* layout) {
    auto* top = new QHBoxLayout;
    auto* create = workflowButton(tr("&New…"), "workflowNew");
    auto* fromDraft = workflowButton(tr("From draft…"), "workflowFromDraft");
    auto* load = workflowButton(tr("&Import…"), "workflowImport");
    auto* teamFolder = workflowButton(tr("Team folder…"), "workflowTeam");
    for (auto* action : {create, fromDraft, load, teamFolder}) top->addWidget(action);
    layout->addLayout(top);
    auto* filterRow = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setObjectName("workflowSearch");
    search_->setPlaceholderText(tr("Find templates by name or ID"));
    search_->setClearButtonEnabled(true);
    archived_ = new QCheckBox(tr("Show archived"));
    filterRow->addWidget(search_, 1);
    filterRow->addWidget(archived_);
    layout->addLayout(filterRow);
    templates_ = new QListWidget;
    templates_->setObjectName("workflowTemplates");
    templates_->setAccessibleName(tr("Personal templates"));
    layout->addWidget(templates_, 2);
    preview_ = workflowText("workflowOutline");
    preview_->setAccessibleName(tr("Template preview"));
    layout->addWidget(preview_, 3);
    actions(layout);
    connect(create, &QPushButton::clicked, this, [this] { newTemplate(); });
    connect(fromDraft, &QPushButton::clicked, this, &WorkflowShelf::draftRequested);
    connect(load, &QPushButton::clicked, this, &WorkflowShelf::importSources);
    connect(teamFolder, &QPushButton::clicked, this, &WorkflowShelf::team);
    connect(search_, &QLineEdit::textChanged, this, &WorkflowShelf::filter);
    connect(archived_, &QCheckBox::toggled, this, &WorkflowShelf::filter);
    connect(templates_, &QListWidget::currentRowChanged, this, &WorkflowShelf::selectTemplate);
    connect(templates_, &QListWidget::itemActivated, use_, &QPushButton::click);
}

void WorkflowShelf::actions(QVBoxLayout* layout) {
    tools_ = new QWidget;
    auto* row = new QHBoxLayout(tools_);
    row->setContentsMargins(0, 0, 0, 0);
    use_ = workflowButton(tr("&Preview run"), "workflowUse");
    auto* modify = workflowButton(tr("&Edit…"), "workflowEdit");
    auto* more = workflowButton(tr("More"), "workflowTemplateMore");
    auto* menu = new QMenu(more);
    menu->addAction(tr("Copy selected steps…"), this, [this] { if (plan_) copy(*plan_); });
    menu->addAction(tr("Export JSON…"), this, [this] { if (plan_) share(*plan_); });
    more->setMenu(menu);
    archive_ = workflowButton(tr("Archive"), "workflowArchive");
    row->addWidget(use_);
    row->addWidget(modify);
    row->addWidget(archive_);
    row->addWidget(more);
    layout->addWidget(tools_);
    auto* history = new QHBoxLayout;
    versions_ = new QComboBox;
    versions_->setObjectName("workflowVersions");
    versions_->setAccessibleName(tr("Earlier versions"));
    versions_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto* compareButton = workflowButton(tr("Compare or restore…"), "workflowCompareButton");
    history->addWidget(versions_, 1);
    history->addWidget(compareButton);
    layout->addLayout(history);
    connect(versions_, &QComboBox::currentIndexChanged, compareButton, [compareButton](int i) { compareButton->setEnabled(i >= 0); });
    compareButton->setEnabled(false);
    connect(compareButton, &QPushButton::clicked, this, &WorkflowShelf::compare);
    connect(use_, &QPushButton::clicked, this, [this] { if (plan_) emit useRequested(*plan_); });
    connect(modify, &QPushButton::clicked, this, [this] { if (plan_) edit(*plan_); });
    connect(archive_, &QPushButton::clicked, this, &WorkflowShelf::toggleArchive);
    tools_->setEnabled(false);
}

void WorkflowShelf::createRuns(QVBoxLayout* layout) {
    history_ = new QTreeWidget;
    history_->setObjectName("workflowRuns");
    history_->setRootIsDecorated(false);
    history_->setHeaderLabels({tr("Run"), tr("Status"), tr("Last saved"), tr("Attempts"), tr("Unresolved")});
    history_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(workflowLabel(tr("Open a run to inspect attempts, resume, recover an uncertain action or delete its local progress.")));
    layout->addWidget(history_);
    auto* row = new QHBoxLayout;
    auto* open = workflowButton(tr("&Open run"), "workflowOpen");
    auto* refreshButton = workflowButton(tr("&Refresh"), "workflowRefresh");
    layout->addLayout(row);
    row->addWidget(open);
    row->addWidget(refreshButton);
    connect(open, &QPushButton::clicked, this, &WorkflowShelf::openRun);
    connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
    connect(history_, &QTreeWidget::itemActivated, this, &WorkflowShelf::openRun);
}

void WorkflowShelf::setLoading(bool loading) {
    templatesPage_->setEnabled(!loading);
    runsPage_->setEnabled(!loading);
}

void WorkflowShelf::refresh(const QString& select) {
    const auto id = select.isEmpty() ? current_.id : select;
    const auto run = history_->currentItem() ? history_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    setLoading(true);
    workflowTask(this, [library = library_, project = project_] {
        return Index{library.list(), WorkflowRunFile::list(library.config, project)};
    }, [this, id, run, ticket = ++generation_](Index data) {
        if (ticket != generation_) return;
        setLoading(false);
        entries_ = std::move(data.templates);
        runs_ = std::move(data.runs);
        history_->clear();
        for (const auto& item : std::as_const(runs_)) {
            const auto title = item.readable ? item.workflow + QStringLiteral(" · ") + item.run.left(8) : item.run;
            const auto status = item.readable ? workflowStatusName(item.status) : tr("Unreadable");
            auto* row = new QTreeWidgetItem(history_, {title, status, timestamp(item.modified),
                                                     QString::number(item.attempts), QString::number(item.unresolved)});
            row->setData(0, Qt::UserRole, item.run);
            row->setToolTip(0, item.run + '\n' + QString::fromLatin1(item.digest.toHex()));
            if (item.run == run) history_->setCurrentItem(row);
        }
        if (!history_->currentItem()) history_->setCurrentItem(history_->topLevelItem(0));
        {
            QSignalBlocker guard(templates_);
            templates_->clear();
            for (const auto& item : std::as_const(entries_)) {
                QString title = item.name + QStringLiteral(" · ") + item.id + QStringLiteral(" · ") + workflowVersion(item.digest);
                if (item.archived) title.prepend(tr("Archived") + QStringLiteral(" · "));
                templates_->addItem(title);
                if (item.id == id) templates_->setCurrentRow(templates_->count() - 1);
            }
            filter();
        }
        selectTemplate();
    });
}

void WorkflowShelf::filter() {
    const auto search = search_->text().trimmed();
    int first = -1;
    for (int i = 0; i < templates_->count(); ++i) {
        auto* item = templates_->item(i);
        const bool hide = (!archived_->isChecked() && entries_.at(i).archived) ||
                          !item->text().contains(search, Qt::CaseInsensitive);
        item->setHidden(hide);
        if (!hide && first < 0) first = i;
    }
    if (!templates_->currentItem() || templates_->currentItem()->isHidden()) templates_->setCurrentRow(first);
}

void WorkflowShelf::selectTemplate() {
    const auto ticket = ++generation_;
    plan_.reset();
    tools_->setEnabled(false);
    versions_->clear();
    const auto row = templates_->currentRow();
    if (row < 0 || row >= entries_.size()) {
        current_ = {};
        preview_->setPlainText(tr("Create a checklist or import instructions, an existing workflow or checks. Previewing does not run anything."));
        return;
    }
    current_ = entries_.at(row);
    if (!current_.error.isEmpty()) return preview_->setPlainText(current_.error);
    preview_->setPlainText(tr("Reading template…"));
    workflowTask(this, [library = library_, entry = current_] {
        return History{library.load(entry.id, entry.digest), library.versions(entry.id), library.notes(entry.id, entry.digest)};
    }, [this, ticket](History data) {
        if (ticket != generation_) return;
        plan_ = std::move(data.read.plan);
        if (!plan_) return preview_->setPlainText(data.read.error);
        auto summary = workflowOutline(*plan_);
        if (!data.notes.sources.isEmpty()) summary += QStringLiteral("\n\n") + data.notes.summary();
        preview_->setPlainText(summary);
        tools_->setEnabled(true);
        archive_->setText(current_.archived ? tr("Unarchive") : tr("Archive"));
        for (const auto& item : data.versions) {
            if (item.digest == current_.digest) continue;
            versions_->addItem(timestamp(item.modified) + QStringLiteral(" · ") + workflowVersion(item.digest), item.digest);
        }
        versions_->setPlaceholderText(tr("No other versions"));
    });
}

void WorkflowShelf::openRun() {
    const auto index = history_->indexOfTopLevelItem(history_->currentItem());
    if (index < 0 || index >= runs_.size()) return;
    const auto item = runs_.at(index);
    if (!item.readable) {
        const WorkflowRunFile file(library_.config, project_, item.run);
        emit notice(tr("Unreadable progress was kept at %1. Restore a copy and refresh, or start a new run.").arg(file.path()));
        return;
    }
    emit openRequested(item.run);
}

void WorkflowShelf::toggleArchive() {
    if (!plan_) return;
    setLoading(true);
    workflowTask(this, [library = library_, entry = current_] {
        return library.archive(entry, !entry.archived);
    }, [this](const QString& error) {
        emit notice(error.isEmpty() ? tr("Template list updated. All versions were kept.") : error);
        refresh();
    });
}

void WorkflowShelf::compare() {
    if (!plan_ || versions_->currentIndex() < 0) return;
    setLoading(true);
    workflowTask(this, [library = library_, id = current_.id, version = versions_->currentData().toByteArray()] {
        return library.load(id, version);
    }, [this](const WorkflowRead& result) {
        setLoading(false);
        if (!result.plan) return emit notice(result.error);
        if (!plan_) return;
        const auto merged = compareWorkflow(tabs_, plan_, *plan_, *result.plan);
        if (merged) save(*merged, current_);
    });
}

void WorkflowShelf::team() {
    const auto folder = QFileDialog::getExistingDirectory(tabs_, tr("Choose a team template folder"), project_);
    if (folder.isEmpty()) return;
    setLoading(true);
    workflowTask(this, [folder] { return teamWorkflowFiles(folder); }, [this, folder](const QStringList& paths) {
        setLoading(false);
        if (paths.isEmpty()) return emit notice(tr("No *.workflow.json, *.workflow.yaml or *.workflow.yml files here."));
        QStringList names;
        for (const auto& path : paths) names << QDir(folder).relativeFilePath(path);
        bool ok = false;
        const auto name = QInputDialog::getItem(tabs_, tr("Team templates"), tr("Read one definition"), names, 0, false, &ok);
        if (!ok || !names.contains(name)) return;
        const auto path = paths.at(names.indexOf(name));
        setLoading(true);
        workflowTask(this, [path, project = project_] { return readWorkflowFile(path, project); },
                     [this, path](const WorkflowRead& result) {
            setLoading(false);
            if (!result.plan) return emit notice(result.error);
            if (auto edited = editWorkflow(tabs_, project_, *result.plan, false))
                propose(*edited, result.plan, {}, path);
        });
    });
}

void WorkflowShelf::importSources() {
    WorkflowImportNotes notes;
    std::optional<Plan> original;
    if (auto plan = editWorkflow(tabs_, project_, {}, true, &notes, &original)) propose(*plan, original, notes);
}

void WorkflowShelf::propose(Plan plan, std::optional<Plan> imported, const WorkflowImportNotes& notes, const QString& path) {
    setLoading(true);
    workflowTask(this, [library = library_, id = plan.id] {
        LocalVersions result;
        result.current = library.current(id);
        const auto& entry = result.current;
        if (!entry.digest.isEmpty()) result.local = library.load(id, entry.digest);
        if (!entry.base.isEmpty()) result.base = library.load(id, entry.base);
        return result;
    }, [this, plan, imported, notes, path](const LocalVersions& data) {
        setLoading(false);
        if (!data.current.error.isEmpty()) return emit notice(data.current.error);
        if (!data.local.error.isEmpty()) return emit notice(data.local.error);
        auto next = plan;
        if (data.local.plan && data.current.digest != workflowDigest(plan)) {
            auto merged = compareWorkflow(tabs_, data.base.plan, *data.local.plan, plan);
            if (!merged) return;
            next = *merged;
        }
        save(next, data.current, imported, notes, path);
    });
}

void WorkflowShelf::save(const Plan& plan, const WorkflowTemplate& expected, const std::optional<Plan>& imported,
                         const WorkflowImportNotes& notes, const QString& path) {
    if (expected.id != plan.id) return propose(plan, imported, notes, path);
    if (!workflowConfirm(tabs_, tr("Save personal template"),
                         tr("Save %1 · %2 under this ID? Existing runs keep their original versions.").arg(plan.name, plan.id),
                         workflowOutline(plan) + QStringLiteral("\n\n") + notes.summary())) return;
    setLoading(true);
    workflowTask(this, [library = library_, project = project_, plan, expected, imported, path, notes] {
        QList<WorkflowSource> files;
        for (const auto& source : notes.sources) {
            if (!source.origin.isEmpty()) files.append({.path = source.origin, .digest = source.digest, .bytes = source.bytes});
        }
        if (!files.isEmpty()) {
            const auto issue = verifyWorkflowSources(files);
            if (!issue.isEmpty()) return issue;
        }
        if (!path.isEmpty()) {
            const auto read = readWorkflowFile(path, project);
            if (!read.plan || !imported || workflowDigest(*read.plan) != workflowDigest(*imported))
                return tr("The selected source changed. Preview it again.");
        }
        const auto problem = workflowProblem(plan, project);
        if (!problem.isEmpty()) return problem;
        const bool same = imported && imported->id == plan.id;
        return library.save(plan, expected.revision, same ? imported : std::nullopt, notes);
    }, [this, id = plan.id](const QString& error) {
        if (!error.isEmpty()) {
            setLoading(false);
            emit notice(error);
            return;
        }
        search_->clear();
        tabs_->setCurrentWidget(templatesPage_);
        refresh(id);
        emit notice(tr("Saved %1 in personal templates.").arg(id));
    });
}

void WorkflowShelf::newTemplate(const Plan& initial) {
    WorkflowImportNotes notes;
    if (auto edited = editWorkflow(tabs_, project_, initial, false, &notes)) propose(*edited, {}, notes);
}

void WorkflowShelf::fromDraft(const HandoffDraft& draft) {
    if (draft.empty()) return emit notice(tr("First select a problem, comment or test and open its handoff draft."));
    Plan plan{.id = "new-workflow", .name = tr("My workflow")};
    WorkflowHandoff task;
    task.scope = draft.scope();
    for (const auto& item : draft.criteria())
        task.criteria.append({QStringLiteral("criterion-%1").arg(task.criteria.size() + 1), item.text});
    plan.steps.append({.id = "handoff", .goal = draft.goal, .task = task});
    newTemplate(plan);
}

void WorkflowShelf::copy(const Plan& plan) {
    if (auto selected = chooseWorkflowItems(tabs_, plan, false)) {
        selected->id = selected->id.left(WorkflowLimits::kId - 5) + QStringLiteral("-copy");
        newTemplate(*selected);
    }
}

void WorkflowShelf::edit(const Plan& plan) {
    WorkflowImportNotes notes;
    if (auto edited = editWorkflow(tabs_, project_, plan, false, &notes)) {
        if (plan.id == current_.id && workflowDigest(plan) == current_.digest)
            save(*edited, current_, {}, notes);
        else propose(*edited, {}, notes);
    }
}

void WorkflowShelf::share(const Plan& plan) {
    auto selected = chooseWorkflowItems(tabs_, plan, true);
    if (!selected) return;
    const auto suggested = QDir(project_).filePath(selected->id + QStringLiteral(".workflow.json"));
    const auto path = QFileDialog::getSaveFileName(tabs_, tr("Save a new workflow JSON file"), suggested, tr("JSON (*.json)"),
                                                    nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty()) return;
    workflowTask(this, [path, chosen = *selected] { return exportWorkflow(path, chosen); }, [this, path](const QString& error) {
        emit notice(error.isEmpty() ? tr("Exported %1").arg(path) : error);
    });
}

void WorkflowShelf::locate(const QString& workflow, const QByteArray& digest) {
    const auto path = QFileDialog::getOpenFileName(tabs_, tr("Locate the original workflow"), project_, filters());
    if (path.isEmpty()) return;
    workflowTask(this, [library = library_, workflow, digest, path] {
        auto read = readWorkflowFile(path);
        if (!read.plan) return read.error;
        if (read.plan->id != workflow) return tr("The selected workflow has a different ID.");
        return library.repair(*read.plan, digest);
    }, [this](const QString& error) {
        if (error.isEmpty()) emit restored();
        else emit notice(error);
    });
}

}  // namespace je
