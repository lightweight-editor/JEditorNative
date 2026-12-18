// MainWindow 的圖片與媒體：圖片在分頁裡看（工作執行緒解碼），音訊與影片交給獨立的 JEditorMedia 播放。
// The image and media part of MainWindow: images open in a tab (decoded on a worker), and audio and video play in
// the separate JEditorMedia program.

#include "ui/MainWindow.h"

#include "core/LspTypes.h"
#include "ui/ImageViewer.h"
#include "ui/MediaPlayerClient.h"

#include <QDesktopServices>
#include <QFileInfo>
#include <QStatusBar>
#include <QTabWidget>
#include <QUrl>

namespace je {

namespace {

constexpr int kStatusMs = 6000;

}  // namespace

void MainWindow::openImage(const QString& path) {
    for (int i = 0; i < tabs_->count(); ++i) {
        if (auto* viewer = qobject_cast<ImageViewer*>(tabs_->widget(i)); viewer && pathKey(viewer->filePath()) == pathKey(path)) {
            tabs_->setCurrentIndex(i);
            return;
        }
    }
    auto* viewer = new ImageViewer(path, tabs_);
    connect(viewer, &ImageViewer::editAsTextRequested, this, [this](const QString& file) {
        openingAsText_ = true;
        openFile(file);
        openingAsText_ = false;
    });
    const int index = tabs_->addTab(viewer, QFileInfo(path).fileName());
    tabs_->setTabToolTip(index, path);
    tabs_->setCurrentIndex(index);
}

void MainWindow::openMedia(const QString& path) {
    if (!media_) {
        media_ = new MediaPlayerClient(this);
    }
    if (media_->open(path)) {
        statusBar()->showMessage(tr("Playing %1").arg(QFileInfo(path).fileName()), kStatusMs);
        return;
    }
    // 沒有安裝播放器時交給系統預設的程式 / Without the player, hand the file to the system's default program.
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

}  // namespace je
