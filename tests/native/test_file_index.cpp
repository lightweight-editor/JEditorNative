#include "core/FileIndex.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void touch(const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
}

void same(const je::ProjectFiles& actual, const je::ProjectFiles& expected) {
    QCOMPARE(actual.all, expected.all);
    QCOMPARE(actual.sources, expected.sources);
    QCOMPARE(actual.tests, expected.tests);
    QCOMPARE(actual.stamps, expected.stamps);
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

    void onlyTouchedPathsAreLookedAt() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        for (const char* name : {"/README.md", "/src/app.py", "/src/old/a.py", "/src/old/b.py", "/tests/test_app.py", "/data/x.csv", "/oldest.py"}) {
            touch(root + name);
        }
        je::ProjectLayout layout(root, {"data"});
        QVERIFY(layout.mark("tests", je::FolderRole::Tests));
        const je::ProjectFiles before = je::scanProject(layout, 1000, nullptr);
        QVERIFY(QDir(root).rename("src/old", "src/new"));
        touch(root + "/src/new/build/out.py");
        touch(root + "/tests/deep/test_more.py");
        touch(root + "/data/y.csv");
        QFile file(root + "/src/app.py");
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("x = 1\n") > 0);
        file.close();
        // 沒有說的就不看，資料夾自己的動靜也不必看 / What is not named is not looked at, and neither is a folder that merely stirred.
        QVERIFY(je::updateProjectFiles(layout, before, {}, 1000).changes.isEmpty());
        QVERIFY(je::updateProjectFiles(layout, before, {root + "/src"}, 1000).changes.isEmpty());
        const QStringList touched{root + "/src/app.py", root + "/src/old", root + "/src/new/", root + "/tests/deep/", root + "/data/y.csv/", root + "/src/new/build/"};
        const je::ProjectUpdate update = je::updateProjectFiles(layout, before, touched, 1000);
        QCOMPARE(update.changes.created, (QStringList{"src/new/a.py", "src/new/b.py", "tests/deep/test_more.py"}));
        QCOMPARE(update.changes.changed, QStringList{"src/app.py"});
        QCOMPARE(update.changes.deleted, (QStringList{"src/old/a.py", "src/old/b.py"}));
        same(update.files, je::scanProject(layout, 1000, nullptr));
        QCOMPARE(update.files.tests, (QStringList{"tests/deep/test_more.py", "tests/test_app.py"}));
        // 和全部重掃一樣不超過上限 / Never above the limit, like a full scan.
        QCOMPARE(je::updateProjectFiles(layout, before, touched, static_cast<int>(before.all.size())).files.all.size(), before.all.size());
    }

    // 隨機改動之後，只看有動靜的路徑和全部重掃的結果要完全相同
    // After random changes, looking at the touched paths only has to give exactly what scanning everything gives.
    void touchedPathsGiveTheSameAsAFullScan() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        QRandomGenerator random(20261225);
        const QStringList folders{"", "src/", "src/pkg/", "src/pkg/build/", "tests/", "lib/", "lib/Deep/", "lib/deep.d/", "out/", "out/keep/"};
        const auto pick = [&random](const QStringList& from) { return from.at(random.bounded(from.size())); };
        for (int i = 0; i < 40; ++i) {
            touch(root + u'/' + pick(folders) + QStringLiteral("f%1.py").arg(random.bounded(30)));
        }
        je::ProjectLayout layout(root, {"out"});
        QVERIFY(layout.mark("lib", je::FolderRole::Tests) && layout.mark("src/pkg", je::FolderRole::Content));
        je::ProjectFiles files = je::scanProject(layout, 1000, nullptr);
        for (int round = 0; round < 200; ++round) {
            QStringList touched;
            for (int step = random.bounded(1, 6); step > 0; --step) {
                const QString folder = pick(folders);
                const QString path = root + u'/' + folder + QStringLiteral("f%1.py").arg(random.bounded(30));
                const QString moved = QStringLiteral("%1/moved%2").arg(root).arg(random.bounded(3));
                switch (random.bounded(4)) {
                case 0:
                    // 資料夾也可能是新的 / The folder may be new as well.
                    if (!folder.isEmpty()) {
                        touched.append(QFileInfo(path).absolutePath() + u'/');
                    }
                    touch(path);
                    touched.append(path + u'/');
                    break;
                case 1: {
                    touch(path);
                    QFile file(path);
                    QVERIFY(file.open(QIODevice::WriteOnly) && file.write(QByteArray(random.bounded(1, 500), 'x')) > 0);
                    touched.append({path + u'/', path});
                    break;
                }
                case 2:
                    QFile::remove(path);
                    touched.append(path);
                    break;
                default: {
                    const QString from = random.bounded(2) == 0 || folder.isEmpty() ? moved : root + u'/' + folder.chopped(1);
                    const QString to = from == moved && !folder.isEmpty() ? root + u'/' + folder.chopped(1) : moved;
                    if (from != to && !QFileInfo::exists(to) && QFileInfo::exists(from) && QDir().rename(from, to)) {
                        touched.append({from, to + u'/'});
                    }
                }
                }
            }
            const je::ProjectFiles all = je::scanProject(layout, 1000, nullptr);
            const je::ProjectUpdate update = je::updateProjectFiles(layout, files, touched, 1000);
            same(update.files, all);
            if (QTest::currentTestFailed()) {
                qInfo() << "round" << round << touched;
                return;
            }
            const je::ProjectChanges expected = je::compareProjectFiles(files, all);
            QCOMPARE(update.changes.created, expected.created);
            QCOMPARE(update.changes.changed, expected.changed);
            QCOMPARE(update.changes.deleted, expected.deleted);
            files = update.files;
        }
    }

    // 沒有人看著資料夾時只能全部比對，但不能一直做 / Without anyone watching the folder everything has to be compared, but not all the time.
    void comparingEverythingLeavesRoomForOthers() {
        QTemporaryDir dir;
        for (int i = 0; i < 300; ++i) {
            touch(dir.filePath(QStringLiteral("d%1/f%2.txt").arg(i % 20).arg(i)));
        }
        je::FileIndex index;
        index.rebuild(dir.path());
        QTRY_VERIFY(index.isReady());
        constexpr int kSpanMs = 1000;
        constexpr int kLimitMs = 60000;
        QElapsedTimer timer;
        timer.start();
        // 很慢的電腦第一次掃描之後要休息超過一秒 / After its first scan a very slow computer rests for more than a second.
        while (!timer.hasExpired(kSpanMs) || (index.fullComparisons() == 0 && !timer.hasExpired(kLimitMs))) {
            index.detectChanges();
            QTest::qWait(1);
        }
        // 比對再快，每次之後也至少休息 20 毫秒 / However fast a comparison is, at least 20 ms of rest follow it.
        QVERIFY(index.fullComparisons() > 0);
        QVERIFY(index.fullComparisons() <= timer.elapsed() / je::FileIndex::kRestFactor + 2);
        // 有人在等的不能拖 / Somebody who waits is not kept waiting.
        const int before = index.fullComparisons();
        bool done = false;
        index.detectChanges(this, [&done] { done = true; });
        QTRY_VERIFY(done);
        QVERIFY(index.fullComparisons() > before);
        // 有人看著時完全不必 / With somebody watching it is not needed at all.
        index.setTouchedSource([] { return je::TouchedPaths(); });
        index.rebuild(dir.path());
        QTRY_VERIFY(index.isReady());
        const int watched = index.fullComparisons();
        for (int i = 0; i < 20; ++i) {
            done = false;
            index.detectChanges(this, [&done] { done = true; });
            QTRY_VERIFY(done);
            index.verify();
        }
        QCOMPARE(index.fullComparisons(), watched);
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
