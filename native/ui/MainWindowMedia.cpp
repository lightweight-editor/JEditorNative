// MainWindow 的圖片、媒體與網頁：圖片在分頁裡看（工作執行緒解碼），音訊與影片交給獨立的 JEditorMedia 播放，
// 網頁在獨立的 JEditorBrowser 裡瀏覽。
// The image, media and web part of MainWindow: images open in a tab (decoded on a worker), audio and video play in
// the separate JEditorMedia program, and web pages are browsed in the separate JEditorBrowser.

#include "ui/MainWindow.h"

#include "core/BrowserAddress.h"
#include "core/LspTypes.h"
#include "ui/BrowserClient.h"
#include "ui/Icons.h"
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
    const int index = tabs_->addTab(viewer, fileIcon(QFileInfo(path).fileName()), QFileInfo(path).fileName());
    tabs_->setTabToolTip(index, path);
    tabs_->setCurrentIndex(index);
}

void MainWindow::openMedia(const QString& path) {
    if (!media_) {
        media_ = new MediaPlayerClient(this);
        connect(media_, &MediaPlayerClient::failed, this, [this](const QString& file) {
            statusBar()->showMessage(tr("The built-in player could not start, so your system's player opens the file."), kStatusMs);
            QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        });
    }
    if (media_->open(path)) {
        statusBar()->showMessage(tr("Playing %1").arg(QFileInfo(path).fileName()), kStatusMs);
        return;
    }
    // 沒有安裝播放器時交給系統預設的程式 / Without the player, hand the file to the system's default program.
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MainWindow::openWebBrowser() {
    if (!browser_) {
        browser_ = new BrowserClient(this);
        connect(browser_, &BrowserClient::failed, this, [this](const QUrl& url) {
            statusBar()->showMessage(tr("The built-in browser could not start, so your system's browser opens the page."), kStatusMs);
            QDesktopServices::openUrl(url.isEmpty() ? QUrl(QString::fromLatin1(kBrowserHomePage)) : url);
        });
        connect(browser_, &BrowserClient::elementPicked, this, [this](const PageElement& element) {
            bringToFront();
            sendToAgent(pageElementText(element));
        });
    }
    if (browser_->open()) {
        return;
    }
    // 沒有安裝瀏覽器（例如 macOS 版沒有 WebEngine）時開系統瀏覽器的首頁
    // Without the browser (the macOS build has no WebEngine, for one), the system browser opens the home page.
    QDesktopServices::openUrl(QUrl(QString::fromLatin1(kBrowserHomePage)));
}

}  // namespace je
