#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/MarkdownPane.h"

#include <QFile>
#include <QImage>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextBrowser>
#include <QtTest>

namespace {

// 條件成立就立刻繼續；上限放寬，電腦忙碌時才不會誤報
// Waits end as soon as the condition holds; the limit is generous so that a busy computer is not reported as a failure.
constexpr int kTimeoutMs = 30000;

using Layout = je::MarkdownPane::ViewLayout;

struct Preview {
    je::CodeEditor* editor = new je::CodeEditor;
    je::MarkdownPane pane{editor};

    explicit Preview(const QString& text, const QString& path = {}) {
        pane.resize(1080, 720);
        if (!path.isEmpty()) {
            editor->setFilePath(path);
        }
        editor->setLanguage("markdown");
        editor->setPlainText(text);
        pane.show();
        QCoreApplication::processEvents();
    }

    QTextBrowser* show() {
        pane.setViewLayout(Layout::Split);
        return pane.findChild<QTextBrowser*>();
    }
};

QImage icon(int size) {
    QImage image(size, size, QImage::Format_ARGB32);
    image.fill(QColor(Qt::darkBlue));
    return image;
}

}  // namespace

class TestMarkdownPreview : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        je::openSettings()->setValue("markdown/layout", "editor");
    }

    void returnsBeforeParsingAndInstallsOnlyTheLatestRevision() {
        Preview view(QString("## Previous\n\n- [item](doc.md) **bold**\n\n").repeated(2000));
        QVERIFY(!view.pane.findChild<QTextBrowser*>());
        auto* preview = view.show();
        QVERIFY(preview);
        QVERIFY(preview->document()->isEmpty());
        view.editor->setPlainText("# Second\n");
        view.editor->setPlainText("# Latest\n");
        QTRY_COMPARE_WITH_TIMEOUT(preview->toPlainText().trimmed(), QString("Latest"), kTimeoutMs);
        QCOMPARE(preview->document()->thread(), QThread::currentThread());
        QVERIFY(!preview->document()->isUndoRedoEnabled());
        QVERIFY(!view.editor->document()->isModified());
    }

    void hiddenPreviewsCatchUpAndReplacedDocumentsAreReleased() {
        Preview view("# Visible");
        auto* preview = view.show();
        QTRY_COMPARE_WITH_TIMEOUT(preview->toPlainText(), QString("Visible"), kTimeoutMs);
        const QPointer<QTextDocument> previous(preview->document());
        view.pane.setViewLayout(Layout::EditorOnly);
        view.editor->setPlainText("# Hidden");
        QTest::qWait(400);
        QVERIFY(preview->toPlainText() != "Hidden");
        view.pane.setViewLayout(Layout::PreviewOnly);
        QTRY_COMPARE_WITH_TIMEOUT(preview->toPlainText(), QString("Hidden"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(!previous, kTimeoutMs);
        QVERIFY(view.editor->isHidden());
    }

    void cancellationAndClosingDoNotPublishPendingWork() {
        auto& tasks = je::BackgroundTasks::instance();
        {
            Preview view(QString("# Start\n\nLong **preview**\n\n").repeated(3000));
            auto* preview = view.show();
            QTRY_VERIFY_WITH_TIMEOUT(!tasks.active().isEmpty(), kTimeoutMs);
            tasks.cancel(tasks.active().constLast().id);
            QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
            QVERIFY(preview->document()->isEmpty());
            view.editor->setPlainText("# Retry");
            QTRY_COMPARE_WITH_TIMEOUT(preview->toPlainText(), QString("Retry"), kTimeoutMs);
        }
        {
            Preview view(QString("## Closing\n\n").repeated(6000));
            QVERIFY(view.show());
        }
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
    }

    void relativeResourcesAreDecodedOnceAndLinksFollowTheCurrentFolder() {
        QTemporaryDir folder;
        const auto original = folder.filePath("picture.png");
        const auto next = folder.filePath("next.md");
        QVERIFY(icon(40).save(original));
        QFile file(next);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        Preview view("![icon](picture.png)\n\n[chapter](next.md)", folder.filePath("book.md"));
        auto* preview = view.show();
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("chapter"), kTimeoutMs);
        const QUrl url = QUrl::fromLocalFile(original);
        const auto image = preview->document()->resource(QTextDocument::ImageResource, url).value<QImage>();
        QCOMPARE(image.size(), QSize(40, 40));
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::darkBlue));
        QVERIFY(icon(80).save(original));
        const auto cached = preview->document()->resource(QTextDocument::ImageResource, url).value<QImage>();
        QCOMPARE(cached.size(), QSize(40, 40));
        QSignalSpy opened(&view.pane, &je::MarkdownPane::fileLinkActivated);
        emit preview->anchorClicked(QUrl("next.md"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, kTimeoutMs);
        QCOMPARE(opened.first().first().toString(), next);
    }

    void largePreviewsKeepSelectableTextLinksAndScrollPositionOnResize() {
        Preview view(QString("[Chapter](next.md)\n\n") + QString("Next **paragraph**.\n\n").repeated(1600));
        auto* preview = view.show();
        QTRY_COMPARE_WITH_TIMEOUT(preview->document()->blockCount(), 1601, 8000);
        auto* scroll = preview->verticalScrollBar();
        QVERIFY(scroll->maximum() > preview->height());
        const QPointer<QTextDocument> first = preview->document();
        bool link = false;
        for (int y = 0; y < 80 && !link; ++y) {
            link = preview->anchorAt(QPoint(10, y)) == "next.md";
        }
        QVERIFY(link);
        auto found = preview->document()->find("Chapter");
        QVERIFY(found.hasSelection());
        preview->setTextCursor(found);
        QCOMPARE(preview->textCursor().selectedText(), QString("Chapter"));
        QVERIFY(!preview->viewport()->grab().isNull());
        scroll->setValue(scroll->maximum() / 2);
        const int topLine = preview->cursorForPosition(QPoint(10, 20)).blockNumber();
        QVERIFY(topLine > 0);
        view.pane.resize(740, 590);
        QTRY_VERIFY_WITH_TIMEOUT(first.isNull(), 8000);
        QCOMPARE(preview->textCursor().selectedText(), QString("Chapter"));
        QCOMPARE(preview->cursorForPosition(QPoint(10, 20)).blockNumber(), topLine);
        QVERIFY(!preview->document()->isUndoRedoEnabled());
    }

    void imagesOutsideTheDocumentFolderCannotBeFetchedByThePreview() {
        QTemporaryDir folder;
        QVERIFY(QDir(folder.path()).mkdir("docs"));
        const auto privateImage = folder.filePath("private.png");
        QVERIFY(icon(48).save(privateImage));
        Preview view("![other](../private.png)\n\n# Text\n\n" + QString("Item\n\n").repeated(900),
                     folder.filePath("docs/book.md"));
        auto* preview = view.show();
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("Text"), kTimeoutMs);
        const auto result = preview->document()->resource(QTextDocument::ImageResource, QUrl::fromLocalFile(privateImage));
        QVERIFY(result.value<QImage>().size() != QSize(48, 48));
        QVERIFY(result.value<QPixmap>().size() != QSize(48, 48));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestMarkdownPreview)
#include "test_markdown_preview.moc"
