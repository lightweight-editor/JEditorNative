#include "core/ProjectFileChange.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using je::ProjectFileChange;
using je::ProjectFileResult;
using je::ProjectLayout;
using Kind = ProjectFileChange::Kind;
using Outcome = ProjectFileResult::Outcome;

namespace {

QByteArray contents(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestProjectFiles : public QObject {
    Q_OBJECT

private slots:
    void explicitRootsDoNotAuthorizeTreeWritesOutsideThePrimaryFolder() {
        QTemporaryDir dir;
        const auto root = dir.filePath("project");
        const auto attached = dir.filePath("other");
        QVERIFY(QDir().mkpath(root));
        QVERIFY(QDir().mkpath(attached));
        ProjectLayout project(root);
        QVERIFY(project.mark(attached, je::FolderRole::Content));
        const std::atomic_bool cancel = false;
        for (const auto& name : QStringList{"../other/escaped", "src/../../other/escaped", dir.filePath("other/escaped")}) {
            QCOMPARE(je::changeProjectFile(project, {Kind::NewFile, root, name}, cancel).outcome, Outcome::UnsafePath);
            QCOMPARE(je::changeProjectFile(project, {Kind::NewDirectory, root, name}, cancel).outcome, Outcome::UnsafePath);
        }
        QCOMPARE(je::changeProjectFile(project, {Kind::NewFile, attached, "escape.py"}, cancel).outcome, Outcome::UnsafePath);
        QCOMPARE(je::changeProjectFile(project, {Kind::Rename, root, "moved"}, cancel).outcome, Outcome::UnsafePath);
        QCOMPARE(je::changeProjectFile(project, {Kind::Ignore, attached}, cancel).outcome, Outcome::UnsafePath);
        QVERIFY(!QFileInfo::exists(dir.filePath("other/escaped")));
        QVERIFY(!QFileInfo::exists(dir.filePath("other/escape.py")));
        QVERIFY(!QFileInfo::exists(dir.filePath("project/.gitignore")));
    }

    void nestedFilesCanBeCreatedRenamedAndIgnoredWithoutOverwriting() {
        QTemporaryDir dir;
        ProjectLayout project(dir.path());
        const std::atomic_bool cancel = false;
        const auto submit = [&](const ProjectFileChange& change) { return je::changeProjectFile(project, change, cancel); };
        const auto file = dir.filePath("pkg/src/file.py");
        const auto content = QByteArray("# Original\r\n");
        QCOMPARE(submit({Kind::NewFile, dir.path(), "pkg/src/file.py", content}).outcome, Outcome::Applied);
        QCOMPARE(submit({Kind::NewFile, dir.path(), "pkg/src/file.py", "second"}).outcome, Outcome::AlreadyExists);
        QCOMPARE(contents(file), content);
        const auto stale = QFileInfo(file).lastModified().addSecs(-1);
        QCOMPARE(submit({Kind::Rename, file, "stale.py", {}, stale}).outcome, Outcome::Changed);
        QCOMPARE(submit({Kind::Rename, file, "../escape.py"}).outcome, Outcome::UnsafePath);
        QCOMPARE(submit({Kind::Rename, file, "renamed.py"}).outcome, Outcome::Applied);
        QVERIFY(!QFileInfo::exists(file));
        const auto renamed = dir.filePath("pkg/src/renamed.py");
        QCOMPARE(contents(renamed), content);
        QCOMPARE(submit({Kind::NewDirectory, dir.path(), "data/tmp"}).outcome, Outcome::Applied);
        QVERIFY(QFileInfo(dir.filePath("data/tmp")).isDir());
        QCOMPARE(submit({Kind::Rename, dir.filePath("data"), "assets"}).outcome, Outcome::Applied);
        QVERIFY(QFileInfo(dir.filePath("assets/tmp")).isDir());
        const auto ignore = dir.filePath(".gitignore");
        QCOMPARE(submit({Kind::NewFile, dir.path(), ".gitignore", "*.txt"}).outcome, Outcome::Applied);
        QCOMPARE(submit({Kind::Ignore, renamed}).outcome, Outcome::Applied);
        QCOMPARE(submit({Kind::Ignore, dir.filePath("assets/tmp")}).outcome, Outcome::Applied);
        QCOMPARE(contents(ignore), QByteArray("*.txt\n/pkg/src/renamed.py\n/assets/tmp/\n"));
    }

    void ignorePreservesMultipleChunksAndMatchesLiteralFilenamesOnly() {
        QTemporaryDir dir;
        ProjectLayout project(dir.path());
        const std::atomic_bool cancel = false;
        const auto selected = dir.filePath("data[1].txt");
        const auto ignore = dir.filePath(".gitignore");
        const auto original = QByteArray("# repeated\r\n").repeated(15000);
        QCOMPARE(je::changeProjectFile(project, {Kind::NewFile, dir.path(), ".gitignore", original}, cancel).outcome,
                 Outcome::Applied);
        QCOMPARE(je::changeProjectFile(project, {Kind::NewFile, dir.path(), "data[1].txt"}, cancel).outcome, Outcome::Applied);
        QCOMPARE(je::changeProjectFile(project, {Kind::Ignore, selected}, cancel).outcome, Outcome::Applied);
        const auto updated = contents(ignore);
        QCOMPARE(updated.left(original.size()), original);
        QCOMPARE(updated.mid(original.size()), QByteArray("/data\\[1\\].txt\r\n"));
    }

    void linkedFilesAndCancelledJobsStayUntouched() {
        QTemporaryDir dir;
        const auto root = dir.filePath("project");
        QVERIFY(QDir().mkpath(root));
        ProjectLayout project(root);
        const auto target = dir.filePath("secret.txt");
        QFile file(target);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("untouched");
        file.close();
        const auto link = dir.filePath("project/linked.lnk");
        QVERIFY(QFile::link(target, link));
        std::atomic_bool cancel = false;
        QCOMPARE(je::changeProjectFile(project, {Kind::NewFile, root, "linked.lnk"}, cancel).outcome, Outcome::UnsafePath);
        QCOMPARE(je::changeProjectFile(project, {Kind::Rename, link, "renamed"}, cancel).outcome, Outcome::UnsafePath);
        QCOMPARE(contents(target), QByteArray("untouched"));
        cancel.store(true);
        QCOMPARE(je::changeProjectFile(project, {Kind::NewFile, root, "cancelled"}, cancel).outcome, Outcome::Cancelled);
        QVERIFY(!QFileInfo::exists(dir.filePath("project/cancelled")));
    }
};

QTEST_GUILESS_MAIN(TestProjectFiles)
#include "test_project_files.moc"
