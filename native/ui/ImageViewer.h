#pragma once

#include <QImage>
#include <QPointer>
#include <QWidget>

class QLabel;
class QMovie;
class QScrollArea;

namespace je {

/// 圖片分頁：在工作執行緒解碼，超大的圖解碼時就縮小（最多約 16 M 像素），動畫 GIF 用 QMovie 逐格播放。
/// 只在分頁開著時佔記憶體。
/// An image tab: decoded on a worker, very large images reduced while decoding (about 16 M pixels at most), and
/// animated GIFs played frame by frame with QMovie. It holds memory only while the tab is open.
class ImageViewer final : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxSide = 4096;

    explicit ImageViewer(const QString& path, QWidget* parent = nullptr);
    ~ImageViewer() override;

    QString filePath() const { return path_; }
    static bool isImageFile(const QString& path);
    void zoomBy(double factor);
    void fitToWindow();
    void actualSize();
    double zoom() const { return zoom_; }
    QSize imageSize() const { return image_.size(); }

signals:
    void loaded();
    void editAsTextRequested(const QString& path);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void load();
    void showDecoded(const QImage& image, const QSize& original, const QString& format, const QString& error);
    void render();

    QString path_;
    QScrollArea* scroll_;
    QLabel* canvas_;
    QLabel* info_;
    QImage image_;
    QPointer<QMovie> movie_;
    double zoom_ = 1.0;
    bool fit_ = true;
    bool vector_ = false;
};

}  // namespace je
