#pragma once

#include <QByteArray>
#include <QString>
#include <QWidget>

class QSplitter;

namespace je {

class ImageViewer;

/// 一張圖片修改前後並排；放大、捲動時兩邊一起動。沒有的那一邊（新增或刪除）只寫一句說明。
/// An image before and after a change, side by side. Both sides zoom and scroll together. A side that does not exist, for an added or
/// deleted image, just says so.
class ImageComparison final : public QWidget {
    Q_OBJECT

public:
    struct Side {
        QString title;
        QString name;  ///< 看得出格式的檔名 / A file name that tells the format.
        QByteArray content;
    };
    ImageComparison(const Side& before, const Side& after, QWidget* parent);

private:
    ImageViewer* addSide(QSplitter* splitter, const Side& side, const QString& missing);
    void keepTogether(ImageViewer* from, ImageViewer* to);

    bool following_ = false;
};

}  // namespace je
