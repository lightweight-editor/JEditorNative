#include "ui/PlotsPanel.h"
#include "ui/PlotImages.h"

#include <QDir>
#include <QFileSystemWatcher>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtConcurrentRun>
#include <QtTest>

namespace {

QString initialize(je::PlotsPanel& panel, QProcessEnvironment& env) {
    env.remove("MPLBACKEND");
    auto setup = panel.setup();
    auto prepared = QtConcurrent::run([&] { return setup(env); });
    const auto folder = prepared.result();
    panel.watch(folder);
    panel.resize(800, 480);
    panel.show();
    return folder;
}

bool writePng(const QString& path, QColor color) {
    QImage image(640, 480, QImage::Format_ARGB32);
    image.fill(color);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit();
}

QToolButton* findButton(QWidget& panel, const QString& title) {
    for (auto* button : panel.findChildren<QToolButton*>()) {
        if (button->text() == title) {
            return button;
        }
    }
    return nullptr;
}

}  // namespace

class TestPlots : public QObject {
    Q_OBJECT

private slots:
    void ignoresInvalidImagesAndDoesNotDecodeInTheWatcherCallback() {
        je::PlotsPanel panel;
        QProcessEnvironment env;
        const QDir folder(initialize(panel, env));
        QVERIFY(folder.isAbsolute());
        auto* watcher = panel.findChild<QFileSystemWatcher*>();
        auto* thumbnails = panel.findChild<QListWidget*>();
        QVERIFY(watcher && thumbnails);
        int countInside = -1;
        connect(watcher, &QFileSystemWatcher::directoryChanged, &panel, [&] {
            if (countInside < 0) {
                countInside = thumbnails->count();
            }
        });
        QFile file(folder.filePath("000.png"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not an image");
        file.close();
        QVERIFY(writePng(folder.filePath("001.png"), Qt::red));
        QVERIFY(writePng(folder.filePath("002.png"), Qt::blue));
        QTRY_VERIFY(countInside >= 0);
        QCOMPARE(countInside, 0);
        QTRY_COMPARE(thumbnails->count(), 2);
        QTRY_COMPARE(thumbnails->currentRow(), 1);
        auto* view = panel.findChild<QLabel*>();
        QVERIFY(view);
        QTRY_VERIFY(!view->pixmap().isNull());
        QCOMPARE(view->pixmap().toImage().pixelColor(0, 0), QColor(Qt::blue));
        thumbnails->setCurrentRow(0);
        thumbnails->setCurrentRow(1);
        thumbnails->setCurrentRow(0);
        QTRY_VERIFY(!view->pixmap().isNull() && view->pixmap().toImage().pixelColor(0, 0) == QColor(Qt::red));
        thumbnails->setCurrentRow(1);
        auto* closeAll = findButton(panel, "Close All");
        QVERIFY(closeAll);
        closeAll->click();
        QCOMPARE(thumbnails->count(), 0);
        QTRY_VERIFY(!folder.exists("001.png") && !folder.exists("002.png"));
        QVERIFY(view->pixmap().isNull());
        QCOMPARE(thumbnails->count(), 0);
    }

    void keepsNewestFiftyAndCancelsStalePreviews() {
        je::PlotsPanel panel;
        QProcessEnvironment env;
        const QDir folder(initialize(panel, env));
        QVERIFY(folder.isAbsolute());
        auto* thumbnails = panel.findChild<QListWidget*>();
        QVERIFY(thumbnails);
        for (int i = 0; i < je::PlotsPanel::kMaxPlots + 4; ++i) {
            QVERIFY(writePng(folder.filePath(QString("%1.png").arg(i, 3, 10, QChar('0'))), QColor(i, 0, 0)));
        }
        QTRY_COMPARE_WITH_TIMEOUT(thumbnails->count(), je::PlotsPanel::kMaxPlots, 15000);
        QTRY_VERIFY(!folder.exists("000.png"));
        QVERIFY(folder.exists("053.png"));
        auto* close = findButton(panel, "Close Plot");
        QVERIFY(close);
        close->click();
        QTRY_COMPARE(thumbnails->count(), je::PlotsPanel::kMaxPlots - 1);
        QTRY_VERIFY(!folder.exists("053.png"));
        auto* view = panel.findChild<QLabel*>();
        QVERIFY(view);
        QTRY_VERIFY(!view->pixmap().isNull() && view->pixmap().toImage().pixelColor(0, 0) == QColor(52, 0, 0));
    }

    void rejectsOversizedImagesAndPreservesOldExportOnFailure() {
        QTemporaryDir dir;
        const auto path = dir.filePath("input.png");
        const auto target = dir.filePath("out.png");
        QImage tooWide(8193, 1, QImage::Format_RGB32);
        tooWide.fill(Qt::blue);
        QVERIFY(tooWide.save(path));
        QVERIFY(je::readPlot(path).isNull());
        QVERIFY(writePng(target, Qt::green));
        std::atomic_bool cancelled = false;
        QVERIFY(!je::savePlot(path, target, cancelled).isEmpty());
        QCOMPARE(QImage(target).pixelColor(0, 0), QColor(Qt::green));
        QVERIFY(writePng(path, Qt::red));
        cancelled = true;
        QVERIFY(!je::savePlot(path, target, cancelled).isEmpty());
        QCOMPARE(QImage(target).pixelColor(0, 0), QColor(Qt::green));
        cancelled = false;
        QVERIFY(!je::savePlot(dir.filePath("missing.png"), target, cancelled).isEmpty());
        QCOMPARE(QImage(target).pixelColor(0, 0), QColor(Qt::green));
        QVERIFY(je::savePlot(path, target, cancelled).isEmpty());
        QCOMPARE(QImage(target).pixelColor(0, 0), QColor(Qt::red));
    }

    void realMatplotlibShowsInThePanel() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PLOTS_PYTHON");
        if (python.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_PLOTS_PYTHON to Python with matplotlib");
        }
        je::PlotsPanel panel;
        QTemporaryDir dir;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("MPLCONFIGDIR", dir.path());
        env.insert("PYTHONDONTWRITEBYTECODE", "1");
        QVERIFY(!initialize(panel, env).isEmpty());
        QSignalSpy received(&panel, &je::PlotsPanel::plotAdded);
        QProcess process;
        process.setProcessEnvironment(env);
        process.setWorkingDirectory(dir.path());
        process.start(python, {"-s", "-c", "import matplotlib.pyplot as p; p.plot([1, 3, 2]); p.show()"});
        QTRY_VERIFY_WITH_TIMEOUT(process.state() == QProcess::NotRunning, 30000);
        const auto diagnostics = process.readAllStandardError();
        QVERIFY2(process.exitCode() == 0, diagnostics.constData());
        QTRY_COMPARE(received.size(), 1);
        QTRY_VERIFY(!panel.findChild<QLabel*>()->pixmap().isNull());
    }
};

QTEST_MAIN(TestPlots)
#include "test_plots.moc"
