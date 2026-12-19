#include "GitFixture.h"
#include "core/GitShelf.h"

#include <QStandardPaths>

namespace {

QByteArray readFile(const TestRepo& repo, const QString& path) {
    QFile file(repo.dir.filePath(path));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

je::ShelveRequest request(const TestRepo& repo, const QString& directory, const QStringList& paths = {}) {
    je::ShelveRequest result;
    result.directory = directory;
    result.name = QStringLiteral("Work in progress");
    result.head = QString::fromUtf8(repo.git({"rev-parse", "HEAD"}).trimmed());
    for (const auto& file : je::readGitSnapshot(repo.context()).status.files) {
        if (paths.isEmpty() || paths.contains(file.path)) {
            result.files.append(file);
        }
    }
    return result;
}

}  // namespace

class TestShelf : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("git is not on PATH");
        }
        QVERIFY(settings_.isValid());
        qputenv("GIT_CONFIG_GLOBAL", settings_.filePath("gitconfig").toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
    }

    void shelveTwoFilesThenUnshelveRestoresThem() {
        TestRepo repo;
        repo.init();
        QTemporaryDir store;
        const QByteArray example = readFile(repo, "example.txt");
        const QByteArray other = readFile(repo, "other.txt");
        const auto shelved = je::shelveChanges(repo.context(), request(repo, store.path()));
        QVERIFY2(shelved.ok, qPrintable(shelved.error));
        QCOMPARE(repo.git({"status", "--porcelain"}), QByteArray());
        QCOMPARE(readFile(repo, "other.txt"), QByteArray("other\n"));

        const auto shelves = je::listShelves(store.path());
        QCOMPARE(shelves.size(), 1);
        QCOMPARE(shelves.first().name, QStringLiteral("Work in progress"));
        QCOMPARE(shelves.first().files, (QStringList{"example.txt", "other.txt"}));
        QCOMPARE(shelves.first(), shelved.entry);

        const auto applied = je::unshelveChanges(repo.context(), shelves.first(), true);
        QVERIFY2(applied.ok && applied.clean, qPrintable(applied.output));
        QVERIFY(applied.removed);
        QCOMPARE(readFile(repo, "example.txt"), example);
        QCOMPARE(readFile(repo, "other.txt"), other);
        QVERIFY(je::listShelves(store.path()).isEmpty());
    }

    void unshelveKeepsTheShelfWhenAskedOrOnConflict() {
        TestRepo repo;
        repo.init();
        QTemporaryDir store;
        const auto shelved = je::shelveChanges(repo.context(), request(repo, store.path(), {"other.txt"}));
        QVERIFY2(shelved.ok, qPrintable(shelved.error));
        QVERIFY(!repo.git({"status", "--porcelain"}).contains("other.txt"));
        QVERIFY(repo.git({"status", "--porcelain"}).contains("example.txt"));
        // 另一個提交改了同一行 / Another commit changes the same line.
        repo.write("other.txt", "conflicting\n");
        repo.git({"commit", "-am", "conflict"});
        const auto applied = je::unshelveChanges(repo.context(), shelved.entry, true);
        QVERIFY(!applied.clean);
        QVERIFY(!applied.removed);
        QCOMPARE(je::listShelves(store.path()).size(), 1);
    }

    void binaryFilesRoundTrip() {
        TestRepo repo;
        repo.init();
        const QByteArray original("\x00\x01\x02\x03 binary", 11);
        const QByteArray changed("\x00\x09\x08\x07 changed!", 13);
        repo.write("data.bin", original);
        repo.git({"add", "data.bin"});
        repo.git({"commit", "-m", "binary"});
        repo.write("data.bin", changed);
        QTemporaryDir store;
        const auto shelved = je::shelveChanges(repo.context(), request(repo, store.path(), {"data.bin"}));
        QVERIFY2(shelved.ok, qPrintable(shelved.error));
        QCOMPARE(readFile(repo, "data.bin"), original);
        const auto applied = je::unshelveChanges(repo.context(), shelved.entry, false);
        QVERIFY2(applied.clean, qPrintable(applied.output));
        QVERIFY(!applied.removed);
        QCOMPARE(readFile(repo, "data.bin"), changed);
        QCOMPARE(je::listShelves(store.path()).size(), 1);
    }

    void staleSelectionChangesNothing() {
        TestRepo repo;
        repo.init();
        QTemporaryDir store;
        auto stale = request(repo, store.path());
        stale.files.first().worktree = 'D';
        const auto result = je::shelveChanges(repo.context(), stale);
        QVERIFY(!result.ok);
        QVERIFY(result.entry.folder.isEmpty());
        QVERIFY(je::listShelves(store.path()).isEmpty());
        QVERIFY(repo.git({"status", "--porcelain"}).contains("example.txt"));
    }

    void metadataRoundTrip() {
        const QDateTime created = QDateTime::fromMSecsSinceEpoch(1700000000123, QTimeZone::UTC);
        const je::ShelfEntry entry{QStringLiteral("/shelf/x"), QString::fromUtf8("修正 bug #12"), created,
                                   {QStringLiteral("a.py"), QString::fromUtf8("資料/b.py")}};
        const auto parsed = je::parseShelf(je::serializeShelf(entry), entry.folder);
        QVERIFY(parsed.has_value());
        QCOMPARE(*parsed, entry);
        QVERIFY(!je::parseShelf("not json", entry.folder));
        QVERIFY(!je::parseShelf(R"({"format":1,"name":"","created":"2024-01-01T00:00:00Z","files":[]})", entry.folder));
        QCOMPARE(je::shelfFolderName(QString::fromUtf8("修正 bug #12"), created), QStringLiteral("20231114-221320123-_bug_12"));
        QCOMPARE(je::shelfFolderName(QStringLiteral("   "), created), QStringLiteral("20231114-221320123-shelf"));
        QVERIFY(je::shelfDirectory("/config", "/repo").startsWith("/config/shelf/project-"));
    }

    void patchSectionsFollowFileHeaders() {
        const QByteArray patch = "diff --git a/one.txt b/one.txt\n--- a/one.txt\n+++ b/one.txt\n@@ -1 +1 @@\n-a\n+b\n"
                                 "diff --git \"a/tab\\there.txt\" \"b/tab\\there.txt\"\nnew file mode 100644\n"
                                 "diff --git a/with space.txt b/with space.txt\ndeleted file mode 100644\n";
        QCOMPARE(je::patchFilePaths(patch), (QStringList{"one.txt", "tab\there.txt", "with space.txt"}));
        QCOMPARE(je::patchSection(patch, "with space.txt"), QByteArray("diff --git a/with space.txt b/with space.txt\ndeleted file mode 100644\n"));
        QVERIFY(je::patchSection(patch, "one.txt").endsWith("+b\n"));
        QVERIFY(je::patchSection(patch, "missing.txt").isEmpty());
    }

private:
    QTemporaryDir settings_;
};

QTEST_GUILESS_MAIN(TestShelf)
#include "test_shelf.moc"
