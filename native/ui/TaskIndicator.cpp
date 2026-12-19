#include "ui/TaskIndicator.h"

#include "core/BackgroundTasks.h"
#include "ui/UiMetrics.h"

#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QSet>
#include <QWidgetAction>

namespace je {

namespace {

// 以 16 像素行高設計的寬度 / Widths designed for a 16-pixel line height.
constexpr int kTitleWidth = 260;
constexpr int kProgressWidth = 240;
// 顯示已完成數量時標題要讓出位置 / The title leaves room when the done count is shown.
constexpr int kCountedTitleWidth = 185;

}  // namespace

TaskIndicator::TaskIndicator(QWidget* parent) : QToolButton(parent), popup_(new QMenu(this)) {
    setAutoRaise(true);
    setToolTip(tr("Background Tasks"));
    setObjectName(QStringLiteral("backgroundTasks"));
    connect(this, &QToolButton::clicked, this, [this] {
        popup_->popup(mapToGlobal(QPoint(width() - popup_->sizeHint().width(), -popup_->sizeHint().height())));
    });
    connect(&BackgroundTasks::instance(), &BackgroundTasks::changed, this, &TaskIndicator::refresh);
    refresh();
}

TaskIndicator::Row TaskIndicator::addRow(quint64 id, const QString& title) {
    auto* row = new QWidget(popup_);
    auto* layout = new QGridLayout(row);
    auto* label = new QLabel(row);
    label->setTextFormat(Qt::PlainText);
    label->setText(fontMetrics().elidedText(title, Qt::ElideMiddle, scaled(kTitleWidth)));
    label->setToolTip(title.toHtmlEscaped());
    auto* progress = new QProgressBar(row);
    progress->setMinimumWidth(scaled(kProgressWidth));
    progress->setFormat(QStringLiteral("%v / %m"));
    progress->setAccessibleName(title);
    auto* cancel = new QToolButton(row);
    cancel->setText(tr("Cancel"));
    cancel->setAccessibleName(tr("Cancel %1").arg(title));
    connect(cancel, &QToolButton::clicked, this, [id] { BackgroundTasks::instance().cancel(id); });
    layout->addWidget(label, 0, 0);
    layout->addWidget(progress, 1, 0);
    layout->addWidget(cancel, 0, 1, 2, 1);
    auto* action = new QWidgetAction(popup_);
    action->setDefaultWidget(row);
    popup_->addAction(action);
    return {action, label, progress, cancel};
}

void TaskIndicator::refresh() {
    const auto tasks = BackgroundTasks::instance().active();
    QSet<quint64> active;
    for (const auto& task : tasks) {
        active.insert(task.id);
        if (!rows_.contains(task.id)) {
            rows_.insert(task.id, addRow(task.id, task.title));
        }
        const auto& row = rows_[task.id];
        if (task.total == 0 && task.done > 0) {
            row.label->setText(fontMetrics().elidedText(task.title, Qt::ElideMiddle, scaled(kCountedTitleWidth))
                               + QStringLiteral(" · ") + QString::number(task.done));
        }
        row.progress->setRange(0, task.total);
        row.progress->setValue(task.done);
        row.cancel->setEnabled(!task.cancelling);
        row.cancel->setText(task.cancelling ? tr("Cancelling…") : tr("Cancel"));
    }
    for (auto it = rows_.begin(); it != rows_.end();) {
        if (active.contains(it.key())) {
            ++it;
            continue;
        }
        popup_->removeAction(it->action);
        it->action->deleteLater();
        it = rows_.erase(it);
    }
    if (tasks.isEmpty()) {
        popup_->hide();
    }
    setText(tr("%n task(s)", nullptr, static_cast<int>(tasks.size())));
    setVisible(!tasks.isEmpty());
}

}  // namespace je
