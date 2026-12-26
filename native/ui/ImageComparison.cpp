#include "ui/ImageComparison.h"

#include "ui/ImageViewer.h"

#include <QLabel>
#include <QScrollBar>
#include <QSplitter>
#include <QVBoxLayout>

namespace je {

ImageComparison::ImageComparison(const Side& before, const Side& after, QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("imageComparison"));
    auto* splitter = new QSplitter(this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter);
    ImageViewer* left = addSide(splitter, before, tr("The image did not exist before."));
    ImageViewer* right = addSide(splitter, after, tr("The image was deleted."));
    if (left != nullptr && right != nullptr) {
        left->setObjectName(QStringLiteral("imageBefore"));
        right->setObjectName(QStringLiteral("imageAfter"));
        keepTogether(left, right);
        keepTogether(right, left);
    }
}

ImageViewer* ImageComparison::addSide(QSplitter* splitter, const Side& side, const QString& missing) {
    auto* column = new QWidget(splitter);
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* title = new QLabel(side.content.isEmpty() ? QString() : side.title, column);
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(title);
    splitter->addWidget(column);
    if (side.content.isEmpty()) {
        auto* note = new QLabel(missing, column);
        note->setAlignment(Qt::AlignCenter);
        note->setWordWrap(true);
        layout->addWidget(note, 1);
        return nullptr;
    }
    auto* viewer = new ImageViewer(side.name, side.content, column);
    layout->addWidget(viewer, 1);
    return viewer;
}

void ImageComparison::keepTogether(ImageViewer* from, ImageViewer* to) {
    connect(from, &ImageViewer::zoomed, this, [this, from, to] {
        // 跟著改的那一邊也會通知，不擋下來就會來回不停 / The side that follows reports too, and would send the change back.
        if (!following_) {
            following_ = true;
            to->showLike(*from);
            following_ = false;
        }
    });
    for (const Qt::Orientation direction : {Qt::Horizontal, Qt::Vertical}) {
        connect(from->scrollBar(direction), &QScrollBar::valueChanged, to->scrollBar(direction), &QScrollBar::setValue);
    }
}

}  // namespace je
