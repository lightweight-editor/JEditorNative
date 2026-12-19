#include "ui/ImageViewer.h"


#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLocale>
#include <QMovie>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace je {

namespace {

constexpr double kZoomStep = 1.25;
constexpr double kMinZoom = 0.02;
constexpr double kMaxZoom = 32.0;
// 顯示用副本最多約 3200 萬像素（約 128 MB）/ The displayed copy holds at most about 32 M pixels (about 128 MB).
constexpr double kMaxRenderPixels = 32.0 * 1024 * 1024;
// 動畫只在檔案不大時播放：QMovie 在介面執行緒讀檔 / Animations play only for modest files: QMovie reads on the GUI thread.
constexpr qint64 kMaxAnimationBytes = 20 * 1024 * 1024;

struct Decoded {
    QImage image;
    QSize original;
    QString format;
    QString error;
    bool animated = false;
    bool vector = false;
};

// 只在工作執行緒呼叫：先讀尺寸，太大就要求解碼器直接縮小，不先解出整張
// Worker only: read the size first and, when too big, ask the decoder to scale down instead of decoding it whole.
Decoded decode(const QString& path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    Decoded result;
    result.original = reader.size();
    result.format = QString::fromLatin1(reader.format()).toUpper();
    result.animated = reader.supportsAnimation() && reader.imageCount() > 1;
    // 向量圖（SVG）以兩倍大小點陣化，放大時仍清楚 / Vector images (SVG) are rasterized at twice their size so zooming
    // in stays sharp.
    result.vector = result.format.startsWith(QLatin1String("SVG"));
    QSize target = result.vector ? result.original * 2 : result.original;
    if (target.isValid() && (target.width() > ImageViewer::kMaxSide || target.height() > ImageViewer::kMaxSide)) {
        target = target.scaled(ImageViewer::kMaxSide, ImageViewer::kMaxSide, Qt::KeepAspectRatio);
    }
    if (target.isValid() && target != result.original) {
        reader.setScaledSize(target);
    }
    if (!reader.read(&result.image)) {
        result.error = reader.errorString();
    }
    return result;
}

}  // namespace

ImageViewer::ImageViewer(const QString& path, QWidget* parent)
    : QWidget(parent), path_(path), scroll_(new QScrollArea(this)), canvas_(new QLabel), info_(new QLabel(this)) {
    setObjectName(QStringLiteral("imageViewer"));
    canvas_->setAlignment(Qt::AlignCenter);
    scroll_->setWidget(canvas_);
    scroll_->setAlignment(Qt::AlignCenter);
    scroll_->setWidgetResizable(false);
    auto* bar = new QHBoxLayout;
    const auto button = [this, bar](const QString& text, auto slot) {
        auto* tool = new QToolButton(this);
        tool->setText(text);
        connect(tool, &QToolButton::clicked, this, slot);
        bar->addWidget(tool);
    };
    button(QStringLiteral("−"), [this] { zoomBy(1.0 / kZoomStep); });
    button(QStringLiteral("+"), [this] { zoomBy(kZoomStep); });
    button(tr("Fit"), [this] { fitToWindow(); });
    button(QStringLiteral("1:1"), [this] { actualSize(); });
    // SVG 等文字格式的圖也可以當程式碼編輯 / Text-based images such as SVG can also be edited as code.
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("svg") || suffix == QLatin1String("xpm") || suffix == QLatin1String("xbm")) {
        button(tr("Edit as Text"), [this] { emit editAsTextRequested(path_); });
    }
    bar->addWidget(info_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(bar);
    layout->addWidget(scroll_, 1);
    info_->setText(tr("Loading %1…").arg(QFileInfo(path).fileName()));
    load();
}

ImageViewer::~ImageViewer() = default;

bool ImageViewer::isImageFile(const QString& path) {
    static const QStringList extensions{"png", "jpg", "jpeg", "jfif", "gif", "bmp", "ico", "cur", "webp", "tif", "tiff", "tga", "icns", "wbmp",
                                        "pbm", "pgm", "ppm", "xbm", "xpm", "svg", "svgz"};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}

void ImageViewer::load() {
    auto* watcher = new QFutureWatcher<Decoded>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const Decoded result = watcher->result();
        vector_ = result.vector;
        showDecoded(result.image, result.original, result.format, result.error);
        if (result.animated && result.error.isEmpty() && QFileInfo(path_).size() <= kMaxAnimationBytes) {
            auto* movie = new QMovie(path_, {}, this);
            movie->setCacheMode(QMovie::CacheNone);
            movie_ = movie;
            connect(movie, &QMovie::frameChanged, this, [this] {
                image_ = movie_->currentImage();
                render();
            });
            movie->start();
        }
        emit loaded();
    });
    watcher->setFuture(QtConcurrent::run(decode, path_));
}

void ImageViewer::showDecoded(const QImage& image, const QSize& original, const QString& format, const QString& error) {
    if (!error.isEmpty() || image.isNull()) {
        info_->setText(tr("Could not show this image: %1").arg(error));
        return;
    }
    image_ = image;
    QString text = tr("%1 × %2 · %3 · %4").arg(original.width()).arg(original.height()).arg(format,
                                                                                               QLocale().formattedDataSize(QFileInfo(path_).size()));
    if (!vector_ && image.size() != original) {
        text += tr(" · shown at %1 × %2 to save memory").arg(image.width()).arg(image.height());
    }
    info_->setText(text);
    fitToWindow();
}

void ImageViewer::zoomBy(double factor) {
    fit_ = false;
    zoom_ = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
    render();
}

void ImageViewer::fitToWindow() {
    fit_ = true;
    render();
}

void ImageViewer::actualSize() {
    fit_ = false;
    zoom_ = 1.0;
    render();
}

// 只縮放要顯示的那一張，原圖保持一份 / Only the displayed copy is scaled; the image itself is kept once.
void ImageViewer::render() {
    if (image_.isNull()) {
        return;
    }
    // 向量圖的點陣是兩倍大，縮放以原本大小計算 / A vector image's raster is twice as large; zoom counts from its natural size.
    const double natural = vector_ ? 0.5 : 1.0;
    if (fit_) {
        const QSize area = scroll_->viewport()->size();
        zoom_ = std::min(1.0, std::min(area.width() / (image_.width() * natural), area.height() / (image_.height() * natural)));
    }
    // 放大後的副本是整張點陣：4096 像素的圖放大幾次就要好幾 GB，所以限制它的像素數
    // The zoomed copy is a full raster: a 4096-pixel image zoomed a few times needs gigabytes, so cap its pixel count.
    const double pixels = image_.width() * natural * image_.height() * natural;
    zoom_ = std::min(zoom_, std::max(kMinZoom, std::sqrt(kMaxRenderPixels / pixels)));
    const QSize size(std::max(1, static_cast<int>(std::lround(image_.width() * natural * zoom_))),
                     std::max(1, static_cast<int>(std::lround(image_.height() * natural * zoom_))));
    const auto mode = zoom_ < 1.0 ? Qt::SmoothTransformation : Qt::FastTransformation;
    canvas_->setPixmap(QPixmap::fromImage(size == image_.size() ? image_ : image_.scaled(size, Qt::KeepAspectRatio, mode)));
    canvas_->resize(size);
}

void ImageViewer::wheelEvent(QWheelEvent* event) {
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        zoomBy(event->angleDelta().y() > 0 ? kZoomStep : 1.0 / kZoomStep);
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

void ImageViewer::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (fit_) {
        render();
    }
}

}  // namespace je
