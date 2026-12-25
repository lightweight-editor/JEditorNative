#include "ui/ProblemsPanel.h"

#include "core/AgentHandoff.h"
#include "ui/EmptyHint.h"
#include "ui/IconButton.h"
#include "ui/ItemViewKeys.h"

#include "ui/LspManager.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QDir>
#include <QComboBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QtConcurrentRun>
#include <QHeaderView>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

struct ProblemList {
    struct Group {
        QString path;
        QString title;
        QList<Diagnostic> diagnostics;
    };
    QList<Group> groups;
    int errors = 0;
    int warnings = 0;
    qsizetype group = 0;
    qsizetype index = 0;
};

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kColumnRole = Qt::UserRole + 3;
constexpr int kCellRole = Qt::UserRole + 4;
constexpr int kBatchSize = 96;
constexpr int kRefreshDelayMs = 100;
constexpr int kBarMarginX = 4;
constexpr int kBarMarginY = 2;
constexpr int kScopeProject = 0;
constexpr int kScopeFile = 1;
constexpr int kScopeInspection = 2;
constexpr int kMaxSentProblems = 100;

QString severityName(DiagnosticSeverity severity) {
    switch (severity) {
        case DiagnosticSeverity::Error:
            return QObject::tr("error");
        case DiagnosticSeverity::Warning:
            return QObject::tr("warning");
        case DiagnosticSeverity::Information:
            return QObject::tr("info");
        case DiagnosticSeverity::Hint:
            return QObject::tr("hint");
    }
    return {};
}

std::shared_ptr<ProblemList> prepareRows(const ProblemsByFile& problems, const QString& project) {
    auto view = std::make_shared<ProblemList>();
    const QDir root(project);
    QStringList paths = problems.keys();
    paths.sort(Qt::CaseInsensitive);
    for (const QString& path : std::as_const(paths)) {
        auto diagnostics = problems.value(path);
        if (diagnostics.isEmpty()) {
            continue;
        }
        std::stable_sort(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& left, const Diagnostic& right) {
            if (left.notebookCell != right.notebookCell) {
                return left.notebookCell < right.notebookCell;
            }
            return left.range.start.line < right.range.start.line;
        });
        for (const auto& diagnostic : std::as_const(diagnostics)) {
            view->errors += diagnostic.severity == DiagnosticSeverity::Error ? 1 : 0;
            view->warnings += diagnostic.severity == DiagnosticSeverity::Warning ? 1 : 0;
        }
        const QString title = QStringLiteral("%1  (%2)").arg(root.relativeFilePath(path)).arg(diagnostics.size());
        view->groups.append({path, title, std::move(diagnostics)});
    }
    return view;
}

void addProblem(QTreeWidgetItem* parent, const QString& path, const Diagnostic& diagnostic, const Theme& theme) {
    const QString source = diagnostic.code.isEmpty() ? diagnostic.source
                                                     : QStringLiteral("%1 %2").arg(diagnostic.source, diagnostic.code);
    const int line = diagnostic.range.start.line;
    const int cell = diagnostic.notebookCell;
    const auto where = cell < 0 ? QString::number(line + 1) : QObject::tr("Cell %1 · %2").arg(cell + 1).arg(line + 1);
    auto* item = new QTreeWidgetItem(parent, {severityName(diagnostic.severity) + QStringLiteral(": ") + diagnostic.message,
                                              source.trimmed(), where});
    item->setToolTip(0, diagnostic.message);
    const bool isError = diagnostic.severity == DiagnosticSeverity::Error;
    item->setForeground(0, isError ? theme.errorUnderline
                                   : (diagnostic.severity == DiagnosticSeverity::Warning ? theme.warningUnderline
                                                                                         : theme.foreground));
    item->setData(0, kPathRole, path);
    item->setData(0, kLineRole, line);
    item->setData(0, kColumnRole, diagnostic.range.start.character);
    item->setData(0, kCellRole, cell);
}

}  // namespace

ProblemsPanel::ProblemsPanel(LspManager* manager, QWidget* parent)
    : QWidget(parent), manager_(manager), tree_(new QTreeWidget(this)), scope_(new QComboBox(this)) {
    scope_->addItem(tr("Project Errors"), kScopeProject);
    scope_->addItem(tr("Current File"), kScopeFile);
    scope_->addItem(tr("Inspection Results"), kScopeInspection);
    inspect_ = new QToolButton(this);
    wholeProject_ = new QToolButton(this);
    wholeProject_->setObjectName(QStringLiteral("checkWholeProject"));
    wholeProject_->setCheckable(true);
    wholeProject_->setChecked(LspManager::checksWholeProject());
    wholeProject_->setText(tr("Check Whole Project"));
    wholeProject_->setToolTip(tr("Also show problems in files that are not open. The Python language server then keeps the whole project in memory."));
    showIconOnly(wholeProject_, IconId::Folder);
    connect(wholeProject_, &QToolButton::toggled, manager_, &LspManager::setChecksWholeProject);
    send_ = new QToolButton(this);
    send_->setObjectName(QStringLiteral("sendProblems"));
    send_->setText(tr("Send to Agent"));
    send_->setToolTip(tr("Put the problems shown here in an agent's terminal"));
    showIconOnly(send_, IconId::Terminal);
    connect(send_, &QToolButton::clicked, this, [this] { send(problemsInScope()); });
    notes_ = new QLabel(this);
    notes_->setTextFormat(Qt::PlainText);
    notes_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setInspectionRunning(false);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(scaled(kBarMarginX), scaled(kBarMarginY), scaled(kBarMarginX), scaled(kBarMarginY));
    bar->setSpacing(toolBarSpacing());
    bar->addWidget(scope_);
    bar->addWidget(inspect_);
    bar->addWidget(wholeProject_);
    bar->addWidget(send_);
    bar->addWidget(notes_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(tree_);
    connect(scope_, &QComboBox::currentIndexChanged, this, &ProblemsPanel::scheduleRefresh);

    tree_->setColumnCount(3);
    tree_->setHeaderLabels({tr("Problem"), tr("Source"), tr("Line")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->setUniformRowHeights(true);
    activateOnReturn(tree_);
    EmptyHint::over(tree_, tr("No problems found"));
    connect(tree_, &QTreeWidget::itemActivated, this, &ProblemsPanel::onItemActivated);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &ProblemsPanel::showMenu);
    connect(manager_, &LspManager::diagnosticsChanged, this, [this] {
        if (scope_->currentData().toInt() != kScopeInspection) {
            scheduleRefresh();
        }
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &ProblemsPanel::scheduleRefresh);
}

void ProblemsPanel::scheduleRefresh() {
    ++generation_;
    if (refreshScheduled_) {
        return;
    }
    refreshScheduled_ = true;
    QTimer::singleShot(kRefreshDelayMs, this, [this] {
        refreshScheduled_ = false;
        refresh();
    });
}

void ProblemsPanel::setCurrentFile(const QString& path) {
    currentFile_ = path;
    if (scope_->currentData().toInt() == kScopeFile) {
        scheduleRefresh();
    }
}

void ProblemsPanel::setInspectionRunning(bool running) {
    disconnect(inspect_, &QToolButton::clicked, this, nullptr);
    if (running) {
        inspection_.clear();
        scope_->setCurrentIndex(scope_->findData(kScopeInspection));
        tree_->clear();
        scheduleRefresh();
        inspect_->setText(tr("Stop"));
        inspect_->setToolTip(tr("Cancel inspection"));
        showIconOnly(inspect_, IconId::Stop, IconTone::Error);
        notes_->setText(tr("Inspecting…"));
        notes_->setToolTip({});
        connect(inspect_, &QToolButton::clicked, this, &ProblemsPanel::stopInspectionRequested);
    } else {
        inspect_->setText(tr("Inspect Code"));
        inspect_->setToolTip(tr("Run built-in inspections and available external tools (Alt+Shift+I)"));
        showIconOnly(inspect_, IconId::Run, IconTone::Success);
        notes_->clear();
        connect(inspect_, &QToolButton::clicked, this, &ProblemsPanel::inspectRequested);
    }
}

void ProblemsPanel::resetInspection() {
    inspection_.clear();
    notes_->clear();
    notes_->setToolTip({});
    if (scope_->currentData().toInt() == kScopeInspection) {
        tree_->clear();
        scope_->setCurrentIndex(scope_->findData(kScopeProject));
    }
}

void ProblemsPanel::setInspectionResults(const ProblemsByFile& problems, const QStringList& notes) {
    notes_->setText(notes.value(0));
    notes_->setToolTip(notes.join(u'\n'));
    inspection_ = problems;
    scope_->setCurrentIndex(scope_->findData(kScopeInspection));
    scheduleRefresh();
}

ProblemsByFile ProblemsPanel::problemsInScope() const {
    const int scope = scope_->currentData().toInt();
    if (scope == kScopeInspection) {
        return inspection_;
    }
    ProblemsByFile problems;
    for (const QString& path : manager_->diagnosedPaths()) {
        if (scope == kScopeProject || pathKey(path) == pathKey(currentFile_)) {
            problems.insert(path, manager_->diagnostics(path));
        }
    }
    return problems;
}

void ProblemsPanel::refresh() {
    tree_->clear();
    const auto generation = generation_;
    auto* watcher = new QFutureWatcher<std::shared_ptr<ProblemList>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != generation_) {
            return;
        }
        const auto view = watcher->result();
        if (scope_->currentData().toInt() == kScopeProject) {
            emit countsChanged(view->errors, view->warnings);
        }
        displayBatch(view, generation);
    });
    watcher->setFuture(QtConcurrent::run(prepareRows, problemsInScope(), manager_->projectRoot()));
}

void ProblemsPanel::displayBatch(const std::shared_ptr<ProblemList>& view, quint64 generation) {
    if (generation != generation_) {
        return;
    }
    const Theme& theme = currentTheme();
    int remaining = kBatchSize;
    while (remaining > 0 && view->group < view->groups.size()) {
        const auto& group = view->groups.at(view->group);
        if (!view->index) {
            auto* item = new QTreeWidgetItem(tree_, {group.title});
            item->setToolTip(0, group.path);
            item->setExpanded(true);
        }
        auto* parent = tree_->topLevelItem(static_cast<int>(view->group));
        while (remaining > 0 && view->index < group.diagnostics.size()) {
            addProblem(parent, group.path, group.diagnostics.at(view->index++), theme);
            --remaining;
        }
        if (view->index == group.diagnostics.size()) {
            view->index = 0;
            ++view->group;
        }
    }
    if (view->group < view->groups.size()) {
        QTimer::singleShot(1, this, [this, view, generation] { displayBatch(view, generation); });
    }
}

void ProblemsPanel::send(const ProblemsByFile& problems) {
    if (const QString text = problemsText(problems, manager_->projectRoot(), kMaxSentProblems); !text.isEmpty()) {
        emit sendRequested(QStringLiteral("Please look at these problems:\n\n") + text + u'\n');
    }
}

void ProblemsPanel::showMenu(const QPoint& position) {
    const QTreeWidgetItem* item = tree_->itemAt(position);
    if (item == nullptr) {
        return;
    }
    const QTreeWidgetItem* file = item->parent() == nullptr ? item : item->parent();
    const QString path = file->childCount() > 0 ? file->child(0)->data(0, kPathRole).toString() : QString();
    QList<Diagnostic> chosen = problemsInScope().value(path);
    if (item != file) {
        chosen.removeIf([item](const Diagnostic& each) {
            return each.range.start.line != item->data(0, kLineRole).toInt() || each.range.start.character != item->data(0, kColumnRole).toInt()
                   || each.message != item->toolTip(0);
        });
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(icon(IconId::Terminal), tr("Send to Agent"), this, [this, path, chosen] { send({{path, chosen}}); });
    menu->popup(tree_->viewport()->mapToGlobal(position));
}

void ProblemsPanel::onItemActivated(QTreeWidgetItem* item) {
    if (item == nullptr || item->data(0, kPathRole).isNull()) {
        return;
    }
    const auto path = item->data(0, kPathRole).toString();
    const int line = item->data(0, kLineRole).toInt();
    const int column = item->data(0, kColumnRole).toInt();
    const int cell = item->data(0, kCellRole).toInt();
    if (cell >= 0) {
        emit notebookLocationActivated(path, cell, line, column);
    } else {
        emit locationActivated(path, line, column);
    }
}

}  // namespace je
