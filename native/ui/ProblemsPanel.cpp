#include "ui/ProblemsPanel.h"

#include "ui/LspManager.h"
#include "ui/Theme.h"

#include <QDir>
#include <QHeaderView>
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
    : QWidget(parent), manager_(manager), tree_(new QTreeWidget(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tree_);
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

void ProblemsPanel::refresh() {
    tree_->clear();
    const Theme& theme = currentTheme();
    const QDir root(manager_->projectRoot());
    QStringList paths = manager_->diagnosedPaths();
    paths.sort(Qt::CaseInsensitive);
    int errors = 0;
    int warnings = 0;
    for (const QString& path : paths) {
        QList<Diagnostic> diagnostics = manager_->diagnostics(path);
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
    emit countsChanged(errors, warnings);
}

void ProblemsPanel::onItemActivated(QTreeWidgetItem* item) {
    if (item == nullptr || item->data(0, kPathRole).isNull()) {
        return;
    }
    emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt(),
                           item->data(0, kColumnRole).toInt());
}

}  // namespace je
