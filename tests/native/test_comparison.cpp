#include "core/Comparison.h"
#include "core/TextEncodings.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestComparison : public QObject {
    Q_OBJECT

private slots:
    void largeChangesAreNotReportedAsEqual() {
        const QString left = "start\n" + QString("foo\n").repeated(1400) + "end";
        const QString right = "start\n" + QString("bar\n").repeated(1500) + "end";
        const auto diff = je::compareText(left, right);
        QVERIFY(diff.coarse);
        QCOMPARE(diff.hunks.size(), 1);
        QCOMPARE(je::revertHunk(diff.left, diff.right, diff.hunks.first()).join(u'\n'), left);
        QVERIFY(je::compareText(left, left).hunks.isEmpty());
    }

    void preserveFileFormat() {
        QTemporaryDir dir;
        const QString path = dir.filePath("試驗.py");
        for (const auto& encoding : QStringList{"UTF-8", "UTF-8 BOM", "UTF-16LE", "UTF-16BE"}) {
            const auto bytes = je::encodeText("字\r\n2\r\n", encoding);
            QVERIFY(bytes);
            write(path, *bytes);
            const auto data = je::readComparisonFile(path, true);
            QVERIFY2(data.error.isEmpty(), qPrintable(data.error));
            QCOMPARE(data.encoding, encoding);
            QCOMPARE(data.text, QString("字\n2\n"));
            QCOMPARE(data.separator, QString("\r\n"));
        }
        write(path, "a\r\nb\n");
        QVERIFY(!je::readComparisonFile(path, true).error.isEmpty());
        QVERIFY(je::readComparisonFile(path, false).error.isEmpty());
        write(path, QByteArray("x\0z", 3));
        QVERIFY(!je::readComparisonFile(path, true).error.isEmpty());
    }

    void synchronizeOnlyTheChosenDirection() {
        QTemporaryDir left;
        QTemporaryDir right;
        QDir().mkpath(left.filePath("lib"));
        QDir().mkpath(left.filePath(".git"));
        write(left.filePath(".git/HEAD"), "ignored");
        write(left.filePath("lib/empty"), "");
        write(left.filePath("same"), "equal");
        write(right.filePath("same"), "equal");
        write(left.filePath("binary"), QByteArray("a\0b", 3));
        write(right.filePath("binary"), QByteArray("b\0a", 3));
        write(right.filePath("keep"), "keep");
        const std::atomic_bool cancel(false);
        const auto folders = je::compareFolders(left.path(), right.path(), cancel);
        QVERIFY2(folders.error.isEmpty(), qPrintable(folders.error));
        QCOMPARE(folders.identical, 1);
        QCOMPARE(folders.differences.size(), 3);
        QCOMPARE(folders.skipped, 1);
        const auto plan = je::planTransfers(folders, {0, 1, 2}, je::CopyDirection::ToRight);
        QCOMPARE(plan.size(), 2);
        const auto blocked = je::copyComparedFiles(plan, {plan.last().destination}, cancel);
        QCOMPARE(blocked.copied, 0);
        QVERIFY(!blocked.error.isEmpty());
        QCOMPARE(read(right.filePath("binary")), QByteArray("b\0a", 3));
        const auto result = je::copyComparedFiles(plan, {}, cancel);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.copied, 2);
        QVERIFY(QFileInfo::exists(right.filePath("lib/empty")));
        QCOMPARE(read(right.filePath("binary")), QByteArray("a\0b", 3));
        QCOMPARE(read(right.filePath("keep")), QByteArray("keep"));
        QVERIFY(!QFileInfo::exists(right.filePath(".git")));
        const auto reverse = je::compareFolders(left.path(), right.path(), cancel);
        QCOMPARE(reverse.differences.size(), 1);
        const auto selected = je::planTransfers(reverse, {0}, je::CopyDirection::ToLeft);
        QCOMPARE(je::copyComparedFiles(selected, {}, cancel).copied, 1);
        QCOMPARE(read(left.filePath("keep")), QByteArray("keep"));
    }

    void staleOrProtectedFilesAreNeverReplaced() {
        QTemporaryDir left;
        QTemporaryDir right;
        const auto source = left.filePath("file");
        const auto target = right.filePath("file");
        const std::atomic_bool cancel(false);
        write(source, "aaa");
        const auto scan = [&] {
            return je::planTransfers(je::compareFolders(left.path(), right.path(), cancel), {0}, je::CopyDirection::ToRight);
        };
        const auto missing = scan();
        QCOMPARE(missing.size(), 1);
        write(target, "bbb");
        QVERIFY(!je::copyComparedFiles(missing, {}, cancel).error.isEmpty());
        const auto existing = scan();
        QCOMPARE(existing.size(), 1);
        QVERIFY(!je::copyComparedFiles(existing, {target}, cancel).error.isEmpty());
        QVERIFY(!je::copyComparedFiles(existing, {source}, cancel).error.isEmpty());
        write(source, "ccc");
        QVERIFY(!je::copyComparedFiles(existing, {}, cancel).error.isEmpty());
        QCOMPARE(read(target), QByteArray("bbb"));
        const auto regenerated = scan();
        write(target, "ddd");
        QVERIFY(!je::copyComparedFiles(regenerated, {}, cancel).error.isEmpty());
        const std::atomic_bool canceled(true);
        QVERIFY(!je::copyComparedFiles(scan(), {}, canceled).error.isEmpty());
        QCOMPARE(read(target), QByteArray("ddd"));
    }

    void skipFileLinks() {
        QTemporaryDir left;
        QTemporaryDir right;
        QTemporaryDir outside;
        const QString original = outside.filePath("private.txt");
        write(original, "not in either folder");
        const QString alias = left.filePath("alias.lnk");
        if (!QFile::link(original, alias)) {
            QSKIP("This filesystem does not support file links.");
        }
        const std::atomic_bool cancel(false);
        const auto folders = je::compareFolders(left.path(), right.path(), cancel);
        QVERIFY(folders.error.isEmpty());
        QVERIFY(folders.differences.isEmpty());
        QCOMPARE(folders.skipped, 1);
        QVERIFY(!je::readComparisonFile(alias, false).error.isEmpty());
    }

    void refuseNestedRootsAndStructuralConflicts() {
        QTemporaryDir left;
        QTemporaryDir right;
        const std::atomic_bool cancel(false);
        QDir().mkpath(left.filePath("nested"));
        write(left.filePath("nested/file"), "source");
        write(right.filePath("nested"), "target");
        QVERIFY(!je::compareFolders(left.path(), left.filePath("nested"), cancel).error.isEmpty());
        QVERIFY(!je::compareFolders(right.path(), right.path(), cancel).error.isEmpty());
        const auto folders = je::compareFolders(left.path(), right.path(), cancel);
        QVERIFY(folders.differences.isEmpty());
        QVERIFY(folders.skipped > 0);
        auto forged = folders;
        forged.differences.append({"../outside", QByteArray("notempty"), {}});
        QVERIFY(je::planTransfers(forged, {0}, je::CopyDirection::ToRight).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestComparison)
#include "test_comparison.moc"
