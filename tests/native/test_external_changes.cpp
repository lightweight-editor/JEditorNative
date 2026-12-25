// 其他程式改檔：檔案清單的比對、資料夾監看，以及真正的語言伺服器會不會更新沒開啟的檔案。
// Files changed by other programs: comparing the file list, watching the folder, and whether a real language server
// refreshes what it knows about files that are not open.
#include "core/FileIndex.h"
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "core/LspTypes.h"
#include "core/ProjectWatcher.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <filesystem>

namespace {

constexpr int kServerTimeoutMs = 60000;

bool write(const QString& path, const QByteArray& text) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

}  // namespace

class TestExternalChanges : public QObject {
    Q_OBJECT

private slots:
    void theIndexSaysWhatChanged() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("keep.py"), "a = 1\n") && write(dir.filePath("edit.py"), "b = 1\n") && write(dir.filePath("gone.py"), "c = 1\n"));
        je::FileIndex index;
        index.rebuild(dir.path());
        QTRY_VERIFY(index.isReady());
        QSignalSpy changes(&index, &je::FileIndex::externalChanges);
        QSignalSpy ready(&index, &je::FileIndex::ready);

        bool done = false;
        index.detectChanges(this, [&done] { done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(changes.size(), 0);

        QVERIFY(write(dir.filePath("edit.py"), "b = 22\n") && write(dir.filePath("pkg/new.py"), "d = 1\n") && QFile::remove(dir.filePath("gone.py")));
        done = false;
        index.detectChanges(this, [&done] { done = true; });
        QVERIFY(index.isReady());
        QTRY_VERIFY(done);
        QCOMPARE(changes.size(), 1);
        const auto found = changes.first().first().value<je::ProjectChanges>();
        QCOMPARE(found.created, QStringList{"pkg/new.py"});
        QCOMPARE(found.changed, QStringList{"edit.py"});
        QCOMPARE(found.deleted, QStringList{"gone.py"});
        QCOMPARE(index.files(), (QStringList{"edit.py", "keep.py", "pkg/new.py"}));
        QCOMPARE(ready.size(), 1);
    }

    void aRequestDuringAComparisonGetsItsOwn() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("a.py"), "a = 1\n"));
        je::FileIndex index;
        index.rebuild(dir.path());
        // 索引還沒好就要求，也會等到結果；專案關掉時不會永遠等下去
        // Asking before the index is ready still gets an answer, and closing the project never leaves anyone waiting.
        int answers = 0;
        index.detectChanges(this, [&answers] { ++answers; });
        QTRY_COMPARE(answers, 1);
        index.detectChanges(this, [&answers] { ++answers; });
        // 一次換掉整個檔案：寫到一半被比對到，就會算成兩次修改 / Replaced in one step: compared half written, it would count as two changes.
        QTemporaryDir aside;
        QVERIFY(write(aside.filePath("a.py"), "a = 12345\n"));
        std::filesystem::rename(aside.filePath("a.py").toStdWString(), dir.filePath("a.py").toStdWString());
        QSignalSpy changes(&index, &je::FileIndex::externalChanges);
        index.detectChanges(this, [&answers] { ++answers; });
        QTRY_COMPARE(answers, 3);
        QCOMPARE(changes.size(), 1);
        {
            QObject gone;
            index.detectChanges(&gone, [&answers] { ++answers; });
        }
        index.detectChanges(this, [&answers] { ++answers; });
        index.rebuild({});
        QCOMPARE(answers, 4);
    }

    void theWatcherNoticesChangesInSubfolders() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("deep/inside/a.py"), "a = 1\n"));
        je::ProjectWatcher watcher;
        watcher.setLayout(je::ProjectLayout(dir.path()));
        if (!watcher.isWatching()) {
            QSKIP("this platform has no folder watching; the check on activation is used");
        }
        QSignalSpy activity(&watcher, &je::ProjectWatcher::activity);
        QVERIFY(write(dir.filePath("deep/inside/a.py"), "a = 2\n"));
        QTRY_COMPARE(activity.size(), 1);
        QVERIFY(write(dir.filePath("deep/other/b.py"), "b = 1\n"));
        QTRY_COMPARE(activity.size(), 2);
        // 停止後不再通知，資料夾也刪得掉 / Silent once stopped, and the folder can be removed.
        watcher.setLayout({});
        QVERIFY(write(dir.filePath("deep/inside/a.py"), "a = 3\n"));
        QTest::qWait(2 * je::ProjectWatcher::kQuietMs);
        QCOMPARE(activity.size(), 2);
        QVERIFY(dir.remove());
    }

    void theWatcherSaysWhichPathsMoved() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        QVERIFY(write(root + "/src/a.py", "a = 1\n") && write(root + "/data/raw/x.bin", "x") && write(root + "/.git/index", "x"));
        je::ProjectWatcher watcher;
        QVERIFY(watcher.take().isIncomplete);
        watcher.setLayout(je::ProjectLayout(root, {"data"}));
        if (!watcher.isWatching()) {
            QSKIP("this platform has no folder watching; the check on activation is used");
        }
        QSignalSpy activity(&watcher, &je::ProjectWatcher::activity);
        // 排除的與略過的資料夾再忙也不吵醒編輯器 / However busy they are, excluded and skipped folders never wake the editor.
        for (int i = 0; i < 20; ++i) {
            QVERIFY(write(root + QStringLiteral("/data/raw/%1.bin").arg(i), "y") && write(root + "/.git/index", QByteArray(i + 1, 'y')) && write(root + "/build/out.txt", QByteArray(i + 1, 'z')));
            QTest::qWait(20);
        }
        QTest::qWait(2 * je::ProjectWatcher::kQuietMs);
        // build 是剛出現的，建立它的那一次不算太多 / build has just appeared, and being told of that once is fine.
        QVERIFY(activity.size() <= 1);
        watcher.take();
        activity.clear();
        QVERIFY(write(root + "/src/a.py", "a = 22\n") && QDir(root).rename("src", "lib"));
        const auto told = [&watcher, paths = QStringList()](const QString& path) mutable {
            paths += watcher.take().paths;
            return paths.contains(path);
        };
        // 不必等通知，問了就有 / Asking is enough, without waiting to be told.
        auto moved = told;
        QTRY_VERIFY(moved(root + "/lib/"));
        QVERIFY(moved(root + "/src"));
        QVERIFY(!watcher.take().isIncomplete);
        QTest::qWait(2 * je::ProjectWatcher::kQuietMs);
        QCOMPARE(activity.size(), 0);
    }

    // 真的監看加上真的索引，亂改一陣之後要和全部重掃相同 / A real watcher with a real index: after a storm of changes it has to match a full scan.
    void watchedChangesEndUpInTheIndex() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        for (int i = 0; i < 200; ++i) {
            QVERIFY(write(root + QStringLiteral("/p%1/m%2.py").arg(i % 10).arg(i), "x = 1\n"));
        }
        je::FileIndex index;
        je::ProjectWatcher watcher;
        index.setTouchedSource([&watcher] { return watcher.take(); });
        connect(&index, &je::FileIndex::projectChanged, &watcher, [&] { watcher.setLayout(index.layout()); });
        connect(&watcher, &je::ProjectWatcher::activity, &index, [&index] { index.detectChanges(); });
        index.rebuild(root);
        QTRY_VERIFY(index.isReady());
        if (!watcher.isWatching()) {
            QSKIP("this platform has no folder watching; the check on activation is used");
        }
        for (int i = 0; i < 100; ++i) {
            QVERIFY(write(root + QStringLiteral("/new%1/deep/n%2.py").arg(i % 5).arg(i), "y = 1\n") && write(root + QStringLiteral("/p%1/m%2.py").arg(i % 10).arg(i), QByteArray(i + 7, 'z')));
            if (i % 10 == 9) {
                QVERIFY(QFile::remove(root + QStringLiteral("/p%1/m%2.py").arg((i + 100) % 10).arg(i + 100)));
                QTest::qWait(30);
            }
        }
        QVERIFY(QDir(root).rename("p3", "moved") && QDir(root + "/p4").removeRecursively());
        const QStringList wanted = je::scanProjectFiles(root, 1000);
        QTRY_COMPARE(index.files(), wanted);
        QCOMPARE(index.fullComparisons(), 0);
    }

    void tenThousandFilesAreComparedQuickly() {
        QTemporaryDir dir;
        constexpr int kFolders = 100;
        constexpr int kFilesEach = 100;
        for (int folder = 0; folder < kFolders; ++folder) {
            for (int file = 0; file < kFilesEach; ++file) {
                QVERIFY(write(dir.filePath(QStringLiteral("p%1/m%2.py").arg(folder).arg(file)), "x = 1\n"));
            }
        }
        je::FileIndex index;
        index.rebuild(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(index.isReady(), kServerTimeoutMs);
        QElapsedTimer timer;
        timer.start();
        bool done = false;
        index.detectChanges(this, [&done] { done = true; });
        const qint64 blocked = timer.elapsed();
        QTRY_VERIFY_WITH_TIMEOUT(done, kServerTimeoutMs);
        const qint64 full = timer.elapsed();
        QVERIFY(blocked < 20);
        // 只有一個檔案變了，就不必再看其他一萬個 / With one file changed, there is no need to look at the other ten thousand.
        const QString changed = QFileInfo(dir.path()).absoluteFilePath() + QStringLiteral("/p1/m1.py");
        QVERIFY(write(changed, "x = 22\n"));
        index.setTouchedSource([changed] { return je::TouchedPaths{{changed}, false}; });
        QSignalSpy changes(&index, &je::FileIndex::externalChanges);
        done = false;
        timer.restart();
        index.detectChanges(this, [&done] { done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(changes.size(), 1);
        qInfo("10,000 files compared in %lld ms, %lld ms on the calling thread; one touched file in %lld ms", full, blocked, timer.elapsed());
    }

    void theServerLearnsAboutFilesThatAreNotOpen_data() {
        QTest::addColumn<QStringList>("command");
        const QString ty = qEnvironmentVariable("JEDITOR_TEST_TY");
        const QStringList pyright = je::resolveServerCommand(je::defaultServerCandidates("python"), [](const QString& program) {
            return je::findProgram(program, {});
        });
        QTest::newRow("ty") << (ty.isEmpty() ? QStringList() : QStringList{ty, "server"});
        QTest::newRow("installed server") << pyright;
    }

    void theServerLearnsAboutFilesThatAreNotOpen() {
        QFETCH(QStringList, command);
        if (command.isEmpty()) {
            QSKIP("this language server is not available");
        }
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        const QString main = root + "/main.py";
        const QByteArray source = "import lib\n\nvalue: int = lib.size(1)\n";
        QVERIFY(write(main, source) && write(root + "/lib.py", "def size(x: int) -> int:\n    return x\n"));
        je::FileIndex index;
        index.rebuild(root);
        QTRY_VERIFY(index.isReady());

        je::LspClient client;
        QStringList messages;
        bool answered = false;
        connect(&client, &je::LspClient::diagnosticsPublished, this, [&](const QString& path, const QJsonArray& array) {
            if (je::pathKey(path) == je::pathKey(main)) {
                answered = true;
                messages.clear();
                for (const je::Diagnostic& diagnostic : je::parseDiagnostics(array)) {
                    if (diagnostic.severity == je::DiagnosticSeverity::Error) {
                        messages.append(diagnostic.message);
                    }
                }
            }
        });
        connect(&index, &je::FileIndex::externalChanges, &client,
                [&](const je::ProjectChanges& changes) { client.reportFileChanges(je::fileEvents(root, changes)); });
        QVERIFY(client.start(command, root));
        client.notify("textDocument/didOpen",
                      QJsonObject{{"textDocument", QJsonObject{{"uri", je::pathToUri(main)}, {"languageId", "python"}, {"version", 1},
                                                               {"text", QString::fromUtf8(source)}}}});
        QTRY_VERIFY_WITH_TIMEOUT(answered, kServerTimeoutMs);
        QVERIFY2(messages.isEmpty(), qPrintable(messages.join('\n')));

        QSignalSpy sent(&client, &je::LspClient::messageSent);
        index.detectChanges();
        QTest::qWait(300);
        QCOMPARE(sent.size(), 0);

        QVERIFY(write(root + "/lib.py", "def size(x: str) -> str:\n    return x + x\n"));
        index.detectChanges();
        QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty(), kServerTimeoutMs);
        QVERIFY(write(root + "/lib.py", "def size(x: int) -> int:\n    return x\n"));
        index.detectChanges();
        QTRY_VERIFY_WITH_TIMEOUT(messages.isEmpty(), kServerTimeoutMs);
        QVERIFY(QFile::remove(root + "/lib.py"));
        index.detectChanges();
        QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty(), kServerTimeoutMs);
        QVERIFY(write(root + "/lib.py", "def size(x: int) -> int:\n    return x\n"));
        index.detectChanges();
        QTRY_VERIFY_WITH_TIMEOUT(messages.isEmpty(), kServerTimeoutMs);

        QSignalSpy stopped(&client, &je::LspClient::stopped);
        client.stop();
        QVERIFY(!stopped.isEmpty() || stopped.wait(kServerTimeoutMs));
    }
};

QTEST_MAIN(TestExternalChanges)
#include "test_external_changes.moc"
