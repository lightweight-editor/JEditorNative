#include "ui/LocalHistoryDialog.h"
#include "ui/ItemViewKeys.h"

#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kDialogWidth = 520;
constexpr int kDialogHeight = 420;
constexpr int kRowsPerBatch = 100;

template <class T, class Callback>
void watch(QObject* context, QFuture<T> future, Callback callback) {
    auto* watcher = new QFutureWatcher<T>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, callback] {
        watcher->deleteLater();
        callback(watcher->future().takeResult());
    });
    watcher->setFuture(future);
}

}  // namespace

LocalHistoryDialog::LocalHistoryDialog(LocalHistory* history, const QString& filePath,
                                       std::function<std::optional<QString>()> currentText,
                                       std::function<void(const HistoryTexts&)> revert, QWidget* parent)
    : QDialog(parent), history_(history), filePath_(filePath), currentText_(std::move(currentText)), revert_(std::move(revert)),
      list_(new QListWidget(this)), diff_(new QPushButton(tr("Show Diff"), this)),
      revertButton_(new QPushButton(tr("Revert"), this)), label_(new QPushButton(tr("Put Label…"), this)) {
    setWindowTitle(tr("Local History: %1").arg(QFileInfo(filePath).fileName()));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    auto* row = new QHBoxLayout;
    row->addWidget(diff_);
    row->addWidget(revertButton_);
    row->addStretch(1);
    row->addWidget(label_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(list_, 1);
    layout->addLayout(row);
    layout->addWidget(buttons);
    list_->setUniformItemSizes(true);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(diff_, &QPushButton::clicked, this, &LocalHistoryDialog::showDiff);
    activateOnReturn(list_);
    connect(list_, &QListWidget::itemActivated, this, &LocalHistoryDialog::showDiff);
    connect(revertButton_, &QPushButton::clicked, this, &LocalHistoryDialog::revertSelected);
    connect(label_, &QPushButton::clicked, this, &LocalHistoryDialog::putLabel);
    populate();
}

void LocalHistoryDialog::setBusy(bool busy) {
    const bool enabled = !busy && !revisions_.isEmpty();
    list_->setEnabled(enabled);
    diff_->setEnabled(enabled);
    revertButton_->setEnabled(enabled);
    label_->setEnabled(!busy);
}

void LocalHistoryDialog::populate() {
    setBusy(true);
    list_->clear();
    list_->addItem(tr("Loading…"));
    watch(this, history_->revisionsAsync(filePath_), [this](QList<HistoryRevision> rows) {
        revisions_ = std::move(rows);
        list_->clear();
        appendRows();
    });
}

void LocalHistoryDialog::appendRows() {
    const int end = std::min(list_->count() + kRowsPerBatch, static_cast<int>(revisions_.size()));
    for (int i = list_->count(); i < end; ++i) {
        const auto& revision = revisions_.at(i);
        const QString when = QLocale().toString(revision.time.toLocalTime(), QLocale::LongFormat);
        list_->addItem(revision.label.isEmpty() ? when : QStringLiteral("%1  —  %2").arg(when, revision.label));
    }
    if (end < revisions_.size()) {
        QTimer::singleShot(0, this, &LocalHistoryDialog::appendRows);
        return;
    }
    if (revisions_.isEmpty()) {
        list_->addItem(tr("No local history yet: revisions are recorded when the file is saved or changed on disk."));
    } else {
        const auto found = std::find_if(revisions_.cbegin(), revisions_.cend(),
                                        [this](const HistoryRevision& revision) { return revision.time == initialRevision_; });
        list_->setCurrentRow(found == revisions_.cend() ? 0 : static_cast<int>(found - revisions_.cbegin()));
    }
    setBusy(false);
}

void LocalHistoryDialog::selectRevision(const QDateTime& time) {
    initialRevision_ = time;
    // 清單已載入時立即選取 / Select right away when the list has already loaded.
    for (int row = 0; list_->isEnabled() && row < revisions_.size(); ++row) {
        if (revisions_.at(row).time == time) {
            list_->setCurrentRow(row);
        }
    }
}

const HistoryRevision* LocalHistoryDialog::selected() const {
    const int row = list_->currentRow();
    return row >= 0 && row < revisions_.size() ? &revisions_[row] : nullptr;
}

void LocalHistoryDialog::showDiff() {
    loadSelected(false);
}

void LocalHistoryDialog::revertSelected() {
    loadSelected(true);
}

void LocalHistoryDialog::loadSelected(bool revert) {
    const auto* revision = selected();
    if (!revision || !list_->isEnabled()) {
        return;
    }
    const QString when = QLocale().toString(revision->time.toLocalTime(), QLocale::ShortFormat);
    setBusy(true);
    watch(this, history_->textsAsync(*revision, filePath_, currentText_()), [this, when, revert](const HistoryTexts& texts) {
        setBusy(false);
        if (!texts.valid) {
            QMessageBox::warning(this, tr("Local History"), tr("This revision or the current file could not be read."));
            return;
        }
        if (!revert) {
            showSideBySideDiff(this, windowTitle(), when, texts.selected, tr("Current"), texts.current);
            return;
        }
        if (QMessageBox::question(this, tr("Revert"), tr("Replace the current content with the version from %1?").arg(when))
            == QMessageBox::Yes) {
            revert_(texts);
            accept();
        }
    });
}

void LocalHistoryDialog::putLabel() {
    const QString text = QInputDialog::getText(this, tr("Put Label"), tr("Label:")).trimmed();
    if (text.isEmpty()) {
        return;
    }
    setBusy(true);
    watch(this, history_->labelAsync(filePath_, currentText_(), text), [this](bool recorded) {
        if (!recorded) {
            QMessageBox::warning(this, tr("Local History"), tr("Could not save the labeled revision."));
        }
        populate();
    });
}

}  // namespace je
