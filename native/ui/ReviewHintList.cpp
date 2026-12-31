#include "ui/ReviewHintList.h"

#include "ui/Icons.h"

#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kMaxVisible = 4;

IconId pictureFor(ReviewHint::Kind kind) {
    return kind == ReviewHint::Kind::Dependencies || kind == ReviewHint::Kind::Automation ? IconId::Info : IconId::Warning;
}

}  // namespace

ReviewHintList::ReviewHintList(QWidget* parent) : QWidget(parent), list_(new QListWidget(this)), note_(new QLabel(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(list_);
    layout->addWidget(note_);
    list_->setObjectName(QStringLiteral("reviewHints"));
    list_->setAccessibleName(tr("Worth a second look"));
    list_->setTextElideMode(Qt::ElideRight);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setUniformItemSizes(true);
    note_->setObjectName(QStringLiteral("reviewHintNote"));
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);
    const auto open = [this](const QListWidgetItem* item) { emit activated(hints_.at(list_->row(item))); };
    connect(list_, &QListWidget::itemClicked, this, open);
    hide();
}

void ReviewHintList::setHints(const QString& path, const QList<ReviewHint>& hints, const QString& note) {
    if (path != path_) {
        path_ = path;
        list_->setCurrentRow(-1);
    }
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    if (hints != hints_) {
        const ReviewHint selected = hints_.value(current());
        hints_ = hints;
        list_->clear();
        for (const ReviewHint& hint : std::as_const(hints_)) {
            const QString text = hint.line < 0 ? hint.text : tr("Line %1: %2").arg(QString::number(hint.line + 1), hint.text);
            auto* item = new QListWidgetItem(icon(pictureFor(hint.kind)), text, list_);
            item->setToolTip(Qt::convertFromPlainText(text));
        }
        list_->setCurrentRow(static_cast<int>(hints_.indexOf(selected)));
        const int rows = std::min(count(), kMaxVisible);
        list_->setFixedHeight(rows * std::max(list_->sizeHintForRow(0), 1) + 2 * list_->frameWidth());
    }
    list_->setVisible(!hints_.isEmpty());
    setVisible(!hints_.isEmpty() || !note.isEmpty());
}

int ReviewHintList::current() const {
    return list_->currentRow();
}

bool ReviewHintList::listHasFocus() const {
    return list_->hasFocus();
}

void ReviewHintList::activate(int index) {
    if (index >= 0 && index < count()) {
        list_->setCurrentRow(index);
        emit activated(hints_.at(index));
    }
}

}  // namespace je
