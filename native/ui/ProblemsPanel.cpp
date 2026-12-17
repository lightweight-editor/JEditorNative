#include "ui/ProblemsPanel.h"

#include "ui/LspManager.h"
#include "ui/Theme.h"

#include <QDir>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kColumnRole = Qt::UserRole + 3;
constexpr int kRefreshDelayMs = 100;
constexpr int kScopeProject = 0;
constexpr int kScopeFile = 1;
constexpr int kScopeInspection = 2;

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

}  // namespace

ProblemsPanel::ProblemsPanel(LspManager* manager, QWidget* parent)
    : QWidget(parent), manager_(manager), tree_(new QTreeWidget(this)), scope_(new QComboBox(this)) {
    scope_->addItem(tr("Project Errors"), kScopeProject);
    scope_->addItem(tr("Current File"), kScopeFile);
    scope_->addItem(tr("Inspection Results"), kScopeInspection);
    auto* inspect = new QToolButton(this);
    inspect->setText(tr("Inspect Code"));
    inspect->setToolTip(tr("Run ruff and basedpyright over the whole project (Alt+Shift+I)"));
    inspect->setAutoRaise(true);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    bar->addWidget(scope_);
    bar->addWidget(inspect);
    bar->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(tree_);
    connect(scope_, &QComboBox::currentIndexChanged, this, &ProblemsPanel::scheduleRefresh);
    connect(inspect, &QToolButton::clicked, this, &ProblemsPanel::inspectRequested);
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({tr("Problem"), tr("Source"), tr("Line")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->setUniformRowHeights(true);
    connect(tree_, &QTreeWidget::itemActivated, this, &ProblemsPanel::onItemActivated);
    connect(manager_, &LspManager::diagnosticsChanged, this, &ProblemsPanel::scheduleRefresh);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &ProblemsPanel::scheduleRefresh);
}

void ProblemsPanel::scheduleRefresh() {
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

void ProblemsPanel::setInspectionResults(const ProblemsByFile& problems) {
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
    const Theme& theme = currentTheme();
    const QDir root(manager_->projectRoot());
    const ProblemsByFile problems = problemsInScope();
    QStringList paths = problems.keys();
    paths.sort(Qt::CaseInsensitive);
    int errors = 0;
    int warnings = 0;
    for (const QString& path : paths) {
        QList<Diagnostic> diagnostics = problems.value(path);
        std::stable_sort(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& left, const Diagnostic& right) {
            return left.range.start.line < right.range.start.line;
        });
        auto* fileItem = new QTreeWidgetItem(tree_, {QStringLiteral("%1  (%2)").arg(root.relativeFilePath(path)).arg(diagnostics.size())});
        fileItem->setToolTip(0, path);
        for (const Diagnostic& diagnostic : diagnostics) {
            const QString source = diagnostic.code.isEmpty() ? diagnostic.source
                                                             : QStringLiteral("%1 %2").arg(diagnostic.source, diagnostic.code);
            auto* item = new QTreeWidgetItem(fileItem, {severityName(diagnostic.severity) + QStringLiteral(": ") + diagnostic.message,
                                                        source.trimmed(), QString::number(diagnostic.range.start.line + 1)});
            item->setToolTip(0, diagnostic.message);
            const bool isError = diagnostic.severity == DiagnosticSeverity::Error;
            item->setForeground(0, isError ? theme.errorUnderline
                                           : (diagnostic.severity == DiagnosticSeverity::Warning ? theme.warningUnderline
                                                                                                  : theme.foreground));
            item->setData(0, kPathRole, path);
            item->setData(0, kLineRole, diagnostic.range.start.line);
            item->setData(0, kColumnRole, diagnostic.range.start.character);
            errors += isError ? 1 : 0;
            warnings += diagnostic.severity == DiagnosticSeverity::Warning ? 1 : 0;
        }
    }
    tree_->expandAll();
    // 狀態列的數字一律是整個專案的；其他範圍只影響清單 / The status-bar counts are always project-wide.
    if (scope_->currentData().toInt() == kScopeProject) {
        emit countsChanged(errors, warnings);
    }
}

void ProblemsPanel::onItemActivated(QTreeWidgetItem* item) {
    if (item == nullptr || item->data(0, kPathRole).isNull()) {
        return;
    }
    emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt(),
                           item->data(0, kColumnRole).toInt());
}

}  // namespace je
