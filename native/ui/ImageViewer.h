#pragma once

#include <QImage>
#include <QPointer>
#include <QWidget>

class QLabel;
class QMovie;
class QScrollArea;
class QScrollBar;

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
    /// 不在磁碟上的圖，例如提交裡的；name 的副檔名說明格式。動畫只顯示第一格
    /// An image that is not on disk, such as one in a commit. The suffix of name tells the format. Of an animation, only the first frame is shown.
    ImageViewer(const QString& name, const QByteArray& content, QWidget* parent);
    ~ImageViewer() override;

    QString filePath() const { return path_; }
    static bool isImageFile(const QString& path);
    void zoomBy(double factor);
    void fitToWindow();
    void actualSize();
    double zoom() const { return zoom_; }
    QSize imageSize() const { return image_.size(); }
    /// 用另一個檢視的大小顯示 / Show at the size that another view uses.
    void showLike(const ImageViewer& other);
    QScrollBar* scrollBar(Qt::Orientation direction) const;

signals:
    void loaded();
    /// 使用者改了顯示的大小 / The user changed the size on screen.
    void zoomed();
    void editAsTextRequested(const QString& path);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void load();
    void showDecoded(const QImage& image, const QSize& original, const QString& format, const QString& error);
    void render();

    QString path_;
    /// 解碼完就放掉 / Released once it is decoded.
    QByteArray content_;
    qint64 bytes_ = 0;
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
