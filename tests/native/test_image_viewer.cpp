#include "ui/CodeEditor.h"
#include "ui/ImageViewer.h"
#include "ui/MainWindow.h"
#include "ui/MediaPlayerClient.h"

#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

namespace {

bool writeText(const QString& path, const QByteArray& text) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

QString infoText(je::ImageViewer& viewer) {
    QStringList texts;
    for (auto* label : viewer.findChildren<QLabel*>()) {
        texts.append(label->text());
    }
    return texts.join(u'|');
}

}  // namespace

class TestImageViewer : public QObject {
    Q_OBJECT

private slots:
    void recognisesImagesAndMedia() {
        for (const auto* name : {"a.png", "b.JPG", "c.svg", "d.webp", "e.gif", "f.tiff", "g.ico"}) {
            QVERIFY2(je::ImageViewer::isImageFile(name), name);
        }
        QVERIFY(!je::ImageViewer::isImageFile("main.py"));
        for (const auto* name : {"song.mp3", "clip.MP4", "voice.wav", "a.flac", "b.webm"}) {
            QVERIFY2(je::MediaPlayerClient::isMediaFile(name), name);
        }
        QVERIFY(!je::MediaPlayerClient::isMediaFile("a.png"));
    }

    void decodesOnAWorkerAndShrinksHugeImages() {
        QTemporaryDir dir;
        QImage huge(6000, 300, QImage::Format_RGB32);
        huge.fill(Qt::darkCyan);
        QVERIFY(huge.save(dir.filePath("huge.png")));
        je::ImageViewer viewer(dir.filePath("huge.png"));
        QSignalSpy loaded(&viewer, &je::ImageViewer::loaded);
        QVERIFY(loaded.wait(10000));
        QCOMPARE(viewer.imageSize(), QSize(je::ImageViewer::kMaxSide, 204));
        QVERIFY(infoText(viewer).contains("6000 × 300"));
        QVERIFY(infoText(viewer).contains("to save memory"));
        viewer.actualSize();
        QCOMPARE(viewer.zoom(), 1.0);
        viewer.zoomBy(2.0);
        QCOMPARE(viewer.zoom(), 2.0);
    }

    void rendersSvgSharplyAndOffersTextEditing() {
        QTemporaryDir dir;
        QVERIFY(writeText(dir.filePath("logo.svg"), "<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'>"
                                                    "<rect width='40' height='20' fill='red'/></svg>"));
        je::ImageViewer viewer(dir.filePath("logo.svg"));
        QSignalSpy loaded(&viewer, &je::ImageViewer::loaded);
        QVERIFY(loaded.wait(10000));
        QCOMPARE(viewer.imageSize(), QSize(80, 40));
        QVERIFY2(infoText(viewer).contains("40 × 20"), qPrintable(infoText(viewer)));
        QVERIFY(!infoText(viewer).contains("to save memory"));
        QSignalSpy edit(&viewer, &je::ImageViewer::editAsTextRequested);
        for (auto* button : viewer.findChildren<QToolButton*>()) {
            if (button->text() == "Edit as Text") {
                button->click();
            }
        }
        QCOMPARE(edit.size(), 1);
    }

    void mainWindowOpensImagesInTabsAndClosesThem() {
        QTemporaryDir project;
        QImage small(30, 20, QImage::Format_RGB32);
        small.fill(Qt::yellow);
        QVERIFY(small.save(project.filePath("pic.png")));
        QVERIFY(writeText(project.filePath("icon.svg"), "<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'/>"));
        const QString original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        QVERIFY(!window.openFile(project.filePath("pic.png")));
        auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
        QVERIFY(tabs);
        auto* viewer = qobject_cast<je::ImageViewer*>(tabs->currentWidget());
        QVERIFY(viewer);
        const int count = tabs->count();
        QVERIFY(!window.openFile(project.filePath("pic.png")));
        QCOMPARE(tabs->count(), count);
        emit tabs->tabCloseRequested(tabs->indexOf(viewer));
        QCOMPARE(tabs->count(), count - 1);
        // SVG：先看圖，「當文字編輯」再開成程式碼 / SVG: the image first, then Edit as Text opens the code.
        QVERIFY(!window.openFile(project.filePath("icon.svg")));
        auto* svg = qobject_cast<je::ImageViewer*>(tabs->currentWidget());
        QVERIFY(svg);
        emit svg->editAsTextRequested(project.filePath("icon.svg"));
        QVERIFY(qobject_cast<je::CodeEditor*>(tabs->currentWidget()));
    }
};

QTEST_MAIN(TestImageViewer)
#include "test_image_viewer.moc"
