#include "ui/LocalHistoryDialog.h"

#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 520;
constexpr int kDialogHeight = 420;

}  // namespace

LocalHistoryDialog::LocalHistoryDialog(LocalHistory* history, const QString& filePath, std::function<QString()> currentText,
                                       std::function<void(const QByteArray&)> revert, QWidget* parent)
    : QDialog(parent), history_(history), filePath_(filePath), currentText_(std::move(currentText)), revert_(std::move(revert)),
      list_(new QListWidget(this)) {
    setWindowTitle(tr("Local History: %1").arg(QFileInfo(filePath).fileName()));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    auto* diff = new QPushButton(tr("Show Diff"), this);
    auto* revertButton = new QPushButton(tr("Revert"), this);
    auto* label = new QPushButton(tr("Put Label…"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(diff);
    row->addWidget(revertButton);
    row->addStretch(1);
    row->addWidget(label);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(list_, 1);
    layout->addLayout(row);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(diff, &QPushButton::clicked, this, &LocalHistoryDialog::showDiff);
    connect(list_, &QListWidget::itemActivated, this, &LocalHistoryDialog::showDiff);
    connect(revertButton, &QPushButton::clicked, this, &LocalHistoryDialog::revertSelected);
    connect(label, &QPushButton::clicked, this, &LocalHistoryDialog::putLabel);
    populate();
}

void LocalHistoryDialog::populate() {
    revisions_ = history_->revisions(filePath_);
    list_->clear();
    for (const HistoryRevision& revision : std::as_const(revisions_)) {
        const QString when = QLocale().toString(revision.time.toLocalTime(), QLocale::LongFormat);
        list_->addItem(revision.label.isEmpty() ? when : QStringLiteral("%1  —  %2").arg(when, revision.label));
    }
    if (revisions_.isEmpty()) {
        list_->addItem(tr("No local history yet: revisions are recorded when the file is saved or changed on disk."));
        list_->setEnabled(false);
    } else {
        list_->setCurrentRow(0);
    }
}

const HistoryRevision* LocalHistoryDialog::selected() const {
    const int row = list_->currentRow();
    return row >= 0 && row < revisions_.size() ? &revisions_[row] : nullptr;
}

void LocalHistoryDialog::showDiff() {
    const HistoryRevision* revision = selected();
    if (revision == nullptr) {
        return;
    }
    const QString old = QString::fromUtf8(history_->content(*revision)).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    showSideBySideDiff(parentWidget(), tr("Local History: %1").arg(QFileInfo(filePath_).fileName()),
                       QLocale().toString(revision->time.toLocalTime(), QLocale::ShortFormat), old, tr("Current"),
                       currentText_());
}

void LocalHistoryDialog::revertSelected() {
    const HistoryRevision* revision = selected();
    if (revision == nullptr) {
        return;
    }
    const QString when = QLocale().toString(revision->time.toLocalTime(), QLocale::ShortFormat);
    if (QMessageBox::question(this, tr("Revert"), tr("Replace the current content with the version from %1?").arg(when))
        != QMessageBox::Yes) {
        return;
    }
    revert_(history_->content(*revision));
    accept();
}

void LocalHistoryDialog::putLabel() {
    const QString text = QInputDialog::getText(this, tr("Put Label"), tr("Label:")).trimmed();
    if (text.isEmpty()) {
        return;
    }
    history_->record(filePath_, currentText_().toUtf8(), text);
    populate();
}

}  // namespace je
