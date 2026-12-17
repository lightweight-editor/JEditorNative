#include "core/FileSave.h"
#include "core/LargeFile.h"
#include "core/TextEncodings.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <thread>
#endif

namespace {

bool writeBytes(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

}  // namespace

class TestLargeFile : public QObject {
    Q_OBJECT

private slots:
    void replacementNeverDividesASurrogatePair() {
        const auto before = QString::fromUtf8("abc😀zz");
        const auto after = QString::fromUtf8("abc😎zz");
        const auto changed = je::replacementRange(before, after);
        QCOMPARE(changed.start, 3);
        QCOMPARE(changed.remove, 2);
        QCOMPARE(changed.end, 5);
        QCOMPARE(je::replacementRange(u"same", u"same").remove, 0);
        const auto added = je::replacementRange(u"abc", u"abc!");
        QCOMPARE(added.start, 3);
        QCOMPARE(added.remove, 0);
        QCOMPARE(added.end, 4);
        const auto removed = je::replacementRange(u"alphabeta", u"beta");
        QCOMPARE(removed.start, 0);
        QCOMPARE(removed.remove, 5);
        QCOMPARE(removed.end, 0);
    }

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

    void checkedSaveRefusesReplacementEvenWithMatchingSizeAndTimestamp() {
        QTemporaryDir dir;
        const QString path = dir.filePath("shared.txt");
        QVERIFY(writeBytes(path, "abc\n"));
        std::atomic_bool cancel = false;
        const auto image = je::readLargeFile(path, {}, 0, cancel);
        je::FileSave request;
        request.path = path;
        request.expected = image.revision;
        request.encoding = image.encoding;
        request.separator = image.separator;
        request.text = "my edits\n";
        QVERIFY(writeBytes(path, "def\n"));
        request.expected.modified = QFileInfo(path).lastModified();
        const auto conflict = je::writeFileSnapshot(request, cancel);
        QVERIFY(!conflict.error.isEmpty());
        QCOMPARE(je::readLargeFile(path, {}, 0, cancel).text, QString("def\n"));
        request.expected = je::readLargeFile(path, {}, 0, cancel).revision;
        cancel = true;
        QVERIFY(!je::writeFileSnapshot(request, cancel).error.isEmpty());
        cancel = false;
        QCOMPARE(je::readLargeFile(path, {}, 0, cancel).text, QString("def\n"));
        const auto saved = je::writeFileSnapshot(request, cancel);
        QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        const auto committed = je::readLargeFile(path, {}, 0, cancel);
        QCOMPARE(committed.text, request.text);
        QCOMPARE(committed.revision.digest, saved.revision.digest);
    }

#ifdef Q_OS_WIN
    void temporarySharingViolationDoesNotLoseAnExplicitSave() {
        QTemporaryDir dir;
        const auto path = dir.filePath("shared.txt");
        QVERIFY(writeBytes(path, "original\n"));
        const std::atomic_bool cancel = false;
        je::FileSave request;
        request.path = path;
        request.expected = je::readLargeFile(path, {}, 0, cancel).revision;
        request.encoding = "UTF-8";
        request.separator = "\n";
        request.text = "saved\n";
        HANDLE held = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        QVERIFY(held != INVALID_HANDLE_VALUE);
        std::jthread reader([held] {
            QThread::msleep(55);
            CloseHandle(held);
        });
        const auto saved = je::writeFileSnapshot(request, cancel);
        QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        QCOMPARE(je::readLargeFile(path, {}, 0, cancel).text, request.text);
    }
#endif

    void saveCleanupPreservesSelectedEncodingAndLeavesTheCaretLineAlone() {
        QTemporaryDir dir;
        const QString path = dir.filePath("new.txt");
        const std::atomic_bool cancel = false;
        je::FileSave request;
        request.path = path;
        request.text = QStringLiteral("小計   \nvalue    ");
        request.encoding = "UTF-16BE";
        request.separator = "\r\n";
        request.cleanup = {je::TrailingSpaces::All, true};
        const auto result = je::writeFileSnapshot(request, cancel);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.text, QStringLiteral("小計   \nvalue\n"));
        const auto disk = je::readLargeFile(path, {}, 0, cancel);
        QCOMPARE(disk.text, result.text);
        QCOMPARE(disk.encoding, request.encoding);
        QCOMPARE(disk.separator, request.separator);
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
