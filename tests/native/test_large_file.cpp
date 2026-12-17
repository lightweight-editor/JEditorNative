#include "core/LargeFile.h"
#include "core/TextEncodings.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

bool writeBytes(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

}  // namespace

class TestLargeFile : public QObject {
    Q_OBJECT

private slots:
    void retainsBomAndSeparatorsAndHashesOriginalBytes() {
        QTemporaryDir dir;
        const QString path = dir.filePath("large.txt");
        const QString input = QStringLiteral("晨光😄\r\n").repeated(24000);
        const auto bytes = je::encodeText(input, "UTF-16LE");
        QVERIFY(bytes);
        QVERIFY(writeBytes(path, *bytes));
        const std::atomic_bool cancel = false;
        const auto image = je::readLargeFile(path, {}, 0, cancel);
        QVERIFY2(image.error.isEmpty(), qPrintable(image.error));
        QCOMPARE(image.encoding, QString("UTF-16LE"));
        QCOMPARE(image.separator, QString("\r\n"));
        QCOMPARE(image.text, QStringLiteral("晨光😄\n").repeated(24000));
        QVERIFY(!image.paged());
        QCOMPARE(image.revision.size, bytes->size());
        QVERIFY(!image.revision.digest.isEmpty());
    }

    void pagedViewsPreserveSurrogatePairsAndNormalizedNewlines() {
        QTemporaryDir dir;
        const QString path = dir.filePath("minified.txt");
        const QString row = QStringLiteral("x😄").repeated(30000);
        const QByteArray bytes = (row + "\r\n" + row + "\r" + row).toUtf8();
        QVERIFY(writeBytes(path, bytes));
        const std::atomic_bool cancel = false;
        QString joined;
        int pages = 1;
        for (int page = 0; page < pages; ++page) {
            const auto image = je::readLargeFile(path, {}, page, cancel);
            QVERIFY2(image.error.isEmpty(), qPrintable(image.error));
            QVERIFY(image.paged());
            QVERIFY(!image.text.isEmpty());
            QVERIFY(!image.text.front().isLowSurrogate());
            QVERIFY(!image.text.back().isHighSurrogate());
            pages = static_cast<int>(image.pageStarts.size());
            QCOMPARE(image.page, page);
            QCOMPARE(image.pageStarts.at(page).line, joined.count('\n'));
            QCOMPARE(image.pageStarts.at(page).character, joined.size() - joined.lastIndexOf('\n') - 1);
            joined += image.text;
        }
        QCOMPARE(joined, row + "\n" + row + "\n" + row);
    }

    void boundsVeryDenseFilesAndLooksUpTheirPages() {
        QTemporaryDir dir;
        const QString path = dir.filePath("dense.txt");
        QVERIFY(writeBytes(path, QByteArray("k\r\n").repeated(150000)));
        const std::atomic_bool cancel = false;
        const auto image = je::readLargeFile(path, {}, 0, cancel);
        QVERIFY(image.paged());
        QCOMPARE(image.pageFor({0, 0}), 0);
        QCOMPARE(image.pageFor({150000, 0}), image.pageStarts.size() - 1);
        const int page = image.pageFor({70004, 0});
        QVERIFY(page > 0);
        QVERIFY(image.pageStarts.at(page).line <= 70004);
        QVERIFY(image.pageStarts.at(page + 1).line > 70004);
        const auto selected = je::readLargeFile(path, {}, page, cancel);
        QVERIFY(selected.text.startsWith("k\n"));
        QVERIFY(selected.text.size() < 32768);
    }

    void streamsBeyondTheEditLimit() {
        QTemporaryDir dir;
        const QString path = dir.filePath("big.txt");
        QByteArray bytes = QByteArray("abcdef\r\n").repeated(800000);
        bytes.append("last");
        QVERIFY(writeBytes(path, bytes));
        const std::atomic_bool cancel = false;
        const auto image = je::readLargeFile(path, {}, 0, cancel);
        QVERIFY(image.paged());
        QVERIFY(image.text.size() <= 32768);
        const auto last = je::readLargeFile(path, {}, image.pageFor({800000, 0}), cancel);
        QVERIFY(last.text.endsWith("last"));
        QCOMPARE(last.pageStarts.size(), image.pageStarts.size());
    }

    void cancelledAndMissingInputsNeverYieldPartialEditableText() {
        QTemporaryDir dir;
        const QString path = dir.filePath("gone.txt");
        std::atomic_bool cancel = false;
        QVERIFY(!je::readLargeFile(path, {}, 0, cancel).error.isEmpty());
        QVERIFY(writeBytes(path, "payload"));
        cancel = true;
        const auto image = je::readLargeFile(path, {}, 0, cancel);
        QVERIFY(image.text.isEmpty());
        QVERIFY(image.revision.digest.isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestLargeFile)
#include "test_large_file.moc"
