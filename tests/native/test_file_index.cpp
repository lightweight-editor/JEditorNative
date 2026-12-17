#include "core/FileIndex.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void touch(const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
}

}  // namespace

class TestFileIndex : public QObject {
    Q_OBJECT

private slots:
    void ignoredFoldersAreSkippedAsAWhole() {
        QTemporaryDir dir;
        touch(dir.filePath("src/app.py"));
        touch(dir.filePath("README.md"));
        touch(dir.filePath(".venv/Lib/site.py"));
        touch(dir.filePath("node_modules/x/index.js"));
        touch(dir.filePath("pkg.egg-info/PKG-INFO"));
        touch(dir.filePath("src/__pycache__/app.pyc"));
        const QStringList files = je::scanProjectFiles(dir.path(), 1000);
        QCOMPARE(files, (QStringList{"README.md", "src/app.py"}));
    }

    void excludedFoldersAreSkippedWhateverTheirCase() {
        QTemporaryDir dir;
        touch(dir.filePath("src/app.py"));
        touch(dir.filePath("data/big.csv"));
        touch(dir.filePath("docs/build/out.html"));
        touch(dir.filePath("docs/index.md"));
        const QStringList files = je::scanProjectFiles(dir.path(), 1000, nullptr, {"Data", "docs/build"});
        QCOMPARE(files, (QStringList{"docs/index.md", "src/app.py"}));
    }

    void absoluteExclusionInsideContentRootSkipsTheWholeFolder() {
        QTemporaryDir dir;
        touch(dir.filePath("library/src/code.py"));
        touch(dir.filePath("library/output/report.xml"));
        const QStringList files = je::scanProjectFiles(dir.path(), 1000, nullptr, {dir.filePath("library/output")});
        QCOMPARE(files, QStringList{"library/src/code.py"});
    }

    void nestedRootsDoNotDuplicateFilesOrReviveExcludedTrees() {
        QTemporaryDir dir;
        const auto project = dir.filePath("app");
        touch(dir.filePath("app/src/main.py"));
        touch(dir.filePath("app/src/qa/test_main.py"));
        touch(dir.filePath("app/src/qa/data/secret.json"));
        touch(dir.filePath("app/README.md"));
        touch(dir.filePath("library/src/api.py"));
        touch(dir.filePath("library/data/reports/report.html"));
        touch(dir.filePath("library/vendor/old.py"));
        touch(dir.filePath("library-other/private.txt"));
        je::ProjectLayout layout(project);
        QVERIFY(layout.mark("src/qa", je::FolderRole::Tests));
        QVERIFY(layout.mark("src/qa/data", je::FolderRole::Excluded));
        QVERIFY(layout.mark(dir.filePath("library"), je::FolderRole::Content));
        QVERIFY(layout.mark(dir.filePath("library/src"), je::FolderRole::Sources));
        QVERIFY(layout.mark(dir.filePath("library/data/reports"), je::FolderRole::Sources));
        QVERIFY(layout.mark(dir.filePath("library/data"), je::FolderRole::Excluded));
        je::FileIndex index;
        index.setLayout(layout);
        QTRY_VERIFY(index.isReady());
        QCOMPARE(index.files(), (QStringList{"../library/src/api.py", "../library/vendor/old.py", "README.md",
                                             "src/main.py", "src/qa/test_main.py"}));
        QCOMPARE(index.files(je::ProjectScope::Sources), (QStringList{"../library/src/api.py", "src/main.py"}));
        QCOMPARE(index.files(je::ProjectScope::Tests), QStringList{"src/qa/test_main.py"});

        QSignalSpy ready(&index, &je::FileIndex::ready);
        QSignalSpy changed(&index, &je::FileIndex::projectChanged);
        index.refresh();
        QVERIFY(layout.remove(dir.filePath("library")));
        index.setLayout(layout);
        QTRY_VERIFY(index.isReady());
        QCOMPARE(ready.size(), 1);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(index.files(), (QStringList{"README.md", "src/main.py", "src/qa/test_main.py"}));
    }

    void linksToFilesOutsideTheProjectAreSkipped() {
        QTemporaryDir dir;
        touch(dir.filePath("app/test.py"));
        const auto external = dir.filePath("private.py");
        touch(external);
        QVERIFY(QFile::link(external, dir.filePath("app/outside.lnk")));
        QCOMPARE(je::scanProjectFiles(dir.filePath("app"), 10), QStringList{"test.py"});
    }

    void theLimitStopsTheScan() {
        QTemporaryDir dir;
        for (int i = 0; i < 20; ++i) {
            touch(dir.filePath(QStringLiteral("f%1.txt").arg(i)));
        }
        QCOMPARE(je::scanProjectFiles(dir.path(), 5).size(), 5);
        QVERIFY(je::scanProjectFiles(dir.filePath("missing"), 5).isEmpty());
    }

    void theIndexBuildsOnAWorkerThreadAndCanBeRebuilt() {
        QTemporaryDir dir;
        touch(dir.filePath("a.py"));
        je::FileIndex index;
        QSignalSpy ready(&index, &je::FileIndex::ready);
        index.rebuild(dir.path());
        // 立刻重建：第一次的結果被取消，只有第二次會發出 ready
        // Rebuilt at once: the first scan is cancelled and only the second emits ready.
        index.rebuild(dir.path());
        QVERIFY(ready.wait(5000));
        QCOMPARE(ready.size(), 1);
        QVERIFY(index.isReady());
        QCOMPARE(index.files(), QStringList{"a.py"});
    }
};

QTEST_GUILESS_MAIN(TestFileIndex)
#include "test_file_index.moc"
