#include "core/Checkpoints.h"
#include "core/CrowdedFolders.h"
#include "core/ProjectLayout.h"
#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using je::FolderRole;
using je::ProjectLayout;

class TestProjectLayout : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void aRootIsAnExplicitBoundary() {
        QTemporaryDir home;
        ProjectLayout layout(home.filePath("project"));
        QVERIFY(!layout.mark("", FolderRole::Sources));
        QVERIFY(!layout.mark(".", FolderRole::Excluded));
        QVERIFY(!layout.mark("../library", FolderRole::Content));
        QVERIFY(!layout.mark(home.path(), FolderRole::Content));
        QVERIFY(!layout.mark(home.filePath("unrelated"), FolderRole::Excluded));
        QVERIFY(layout.mark("pkg/../pkg", FolderRole::Sources));
        QVERIFY(layout.mark("pkg", FolderRole::Tests));
        QVERIFY(layout.mark(home.filePath("library"), FolderRole::Content));
        QVERIFY(layout.mark(home.filePath("library/src"), FolderRole::Sources));
        QCOMPARE(layout.folders().size(), 3);
        QCOMPARE(layout.roots(), (QStringList{home.filePath("project"), home.filePath("library")}));
        QVERIFY(layout.contains(home.filePath("project/pkg/test_api.py")));
        QVERIFY(layout.contains(home.filePath("library/src/api.py")));
        QVERIFY(!layout.contains(home.filePath("library-old/src/api.py")));
        QVERIFY(!layout.contains(home.filePath("project/../../secrets")));
        QVERIFY(layout.remove(home.filePath("library")));
        QVERIFY(!layout.contains(home.filePath("library/src/api.py")));
        QCOMPARE(layout.folders().size(), 1);
    }

    // 換過來的人在 PyCharm 早就排除過了 / Whoever comes from PyCharm has excluded them there already.
    void pycharmExclusionsAreUsedUntilTheUserMarksSomething() {
        QTemporaryDir dir;
        const QString project = QFileInfo(dir.path()).canonicalFilePath();
        QVERIFY(ProjectLayout::load(project).folders().isEmpty());
        QVERIFY(QDir(project).mkpath(".idea"));
        QFile module(project + "/.idea/app.iml");
        QVERIFY(module.open(QIODevice::WriteOnly));
        QByteArray text = "<module type='PYTHON_MODULE'><component name='NewModuleRootManager'><content><sourceFolder url='file:/" "/$MODULE_DIR$/src' />";
        for (const char* folder : {"/data", "/out/raw files", "/data", "/.venv", "/dev/build", "/../other", ""}) {
            text += QByteArray("<excludeFolder url='file:/" "/$MODULE_DIR$") + folder + "' />";
        }
        module.write(text + "<excludeFolder url='file:/" "/D:/elsewhere' /></content></component></module>");
        module.close();
        auto layout = ProjectLayout::load(project);
        QCOMPARE(layout.excluded(), (QStringList{"data", "out/raw files"}));
        QCOMPARE(layout.folders().size(), 2);
        // 在這裡改過之後就以這裡的為準，全部取消也算 / Once changed here, what is set here counts, also when nothing is left.
        QVERIFY(layout.remove("data") && layout.remove("out/raw files"));
        layout.save();
        QVERIFY(ProjectLayout::load(project).folders().isEmpty());
    }

    // 建議排除的是裝了很多檔案、又被 Git 忽略的，只提最上層 / What is suggested: folders that hold many files and that Git ignores, only the outermost.
    void crowdedFoldersThatGitIgnoresAreFound() {
        QTemporaryDir dir;
        QStringList files{"README.md", "src/app.py"};
        for (int i = 0; i < 30; ++i) {
            files += {QStringLiteral("assets/raw/%1.bin").arg(i), QStringLiteral("src/gen/%1.py").arg(i), QStringLiteral("data files/%1.csv").arg(i), QStringLiteral("../lib/%1.py").arg(i)};
        }
        const auto crowded = je::crowdedFolders(files, 30);
        QCOMPARE(crowded, (QList<je::CrowdedFolder>{{"assets", 30}, {"assets/raw", 30}, {"data files", 30}, {"src", 31}, {"src/gen", 30}}));
        QVERIFY(je::crowdedFolders(files, 32).isEmpty());
        QVERIFY(QDir(dir.path()).mkpath("assets/raw") && QDir(dir.path()).mkpath("data files") && QDir(dir.path()).mkpath("src/gen"));
        const je::GitContext git = je::checkpointContext(dir.path());
        // 不是 Git 倉庫就沒有建議 / Nothing is suggested outside a Git repository.
        QVERIFY(je::ignoredByGit(git, crowded).isEmpty());
        if (!je::runGitWorker(git, {"init", "-q"}).ok) {
            QSKIP("git is not available");
        }
        QVERIFY(je::ignoredByGit(git, crowded).isEmpty());
        QFile ignore(dir.filePath(".gitignore"));
        QVERIFY(ignore.open(QIODevice::WriteOnly) && ignore.write("/assets/\n/data files/\n") > 0);
        ignore.close();
        QCOMPARE(je::ignoredByGit(git, crowded), (QList<je::CrowdedFolder>{{"assets", 30}, {"data files", 30}}));
    }

    void savedLayoutKeepsLegacyExclusionsAndDoesNotLeakBetweenProjects() {
        QTemporaryDir dir;
        const auto project = dir.filePath("app");
        je::openSettings()->setValue(je::projectKey(project, "excluded"), QStringList{"bin"});
        auto layout = ProjectLayout::load(project);
        QCOMPARE(layout.excluded(), QStringList{"bin"});
        QVERIFY(layout.mark("python", FolderRole::Sources));
        QVERIFY(layout.mark(dir.filePath("pkg"), FolderRole::Content));
        QVERIFY(layout.mark(dir.filePath("pkg/qa"), FolderRole::Tests));
        QVERIFY(layout.mark(dir.filePath("pkg/qa/data"), FolderRole::Excluded));
        layout.save();
        const auto restored = ProjectLayout::load(project);
        QVERIFY(!restored.contains(dir.filePath("pkg/qa/data/private.txt")));
        QVERIFY(restored.contains(dir.filePath("pkg/qa/test_app.py")));
        QCOMPARE(restored.roleAt(dir.filePath("pkg/qa")), std::optional{FolderRole::Tests});
        QCOMPARE(restored.excluded(), (QStringList{"bin", "../pkg/qa/data"}));
        QVERIFY(ProjectLayout::load(dir.filePath("app2")).folders().isEmpty());
        const auto bytes = je::openSettings()->value(je::projectKey(project, "folders")).toByteArray();
        const auto rows = QJsonDocument::fromJson(bytes).array();
        QCOMPARE(rows.first().toObject().value("path").toString(), QString("python"));
        QCOMPARE(rows.last().toObject().value("path").toString(), dir.filePath("pkg/qa"));
    }

    void aFolderRenameOrDeletionUpdatesNestedMarks() {
        QTemporaryDir dir;
        ProjectLayout layout(dir.path());
        QVERIFY(layout.mark("pkg/src", FolderRole::Sources));
        QVERIFY(layout.mark("pkg/qa", FolderRole::Tests));
        QVERIFY(layout.mark("pkg/qa/data", FolderRole::Excluded));
        QVERIFY(layout.mark("pkg2", FolderRole::Content));
        QVERIFY(layout.relocate(dir.filePath("pkg"), dir.filePath("lib")));
        QCOMPARE(layout.roleAt(dir.filePath("lib/src")), std::optional{FolderRole::Sources});
        QCOMPARE(layout.roleAt(dir.filePath("lib/qa")), std::optional{FolderRole::Tests});
        QCOMPARE(layout.excluded(), QStringList{"lib/qa/data"});
        QVERIFY(layout.relocate(dir.filePath("lib"), {}));
        QCOMPARE(layout.folders().size(), 1);
        QCOMPARE(layout.folders().first().path, dir.filePath("pkg2"));
    }

    void fileReferencesUseTheClosestContentOrImportRoot() {
        QTemporaryDir dir;
        ProjectLayout project(dir.filePath("app"));
        QVERIFY(project.mark("modules", FolderRole::Content));
        QVERIFY(project.mark("modules/lib", FolderRole::Sources));
        QVERIFY(project.mark(dir.filePath("outside"), FolderRole::Tests));
        QVERIFY(project.mark(dir.filePath("outside/cache"), FolderRole::Excluded));
        QVERIFY(project.mark(dir.filePath("outside/cache/stale"), FolderRole::Sources));
        const auto source = dir.filePath("app/modules/lib/pkg/util.py");
        QCOMPARE(project.contentRootFor(source), dir.filePath("app/modules"));
        QCOMPARE(project.importRootFor(source), dir.filePath("app/modules/lib"));
        QCOMPARE(project.contentRootFor(dir.filePath("outside/test_one.py")), dir.filePath("outside"));
        QCOMPARE(project.importRootFor(dir.filePath("outside/test_one.py")), dir.filePath("outside"));
        QVERIFY(project.contentRootFor(dir.filePath("outside-other/test_two.py")).isEmpty());
        QCOMPARE(project.workspaceFolders(), (QStringList{project.root(), dir.filePath("app/modules"),
                                                        dir.filePath("app/modules/lib"), dir.filePath("outside")}));
    }

    void corruptedSettingsCannotAttachUnrequestedRoots() {
        QTemporaryDir dir;
        const auto project = dir.filePath("app");
        QJsonArray rows;
        rows.append(QJsonObject{{"path", "../secret"}, {"role", "content"}});
        rows.append(QJsonObject{{"path", dir.path()}, {"role", "sources"}});
        rows.append(QJsonObject{{"path", dir.filePath("other")}, {"role", "unknown"}});
        rows.append(QJsonObject{{"path", "project"}, {"role", "tests"}});
        je::openSettings()->setValue(je::projectKey(project, "folders"), QJsonDocument(rows).toJson());
        const auto layout = ProjectLayout::load(project);
        QCOMPARE(layout.folders().size(), 1);
        QCOMPARE(layout.roots(), QStringList{project});
        QVERIFY(!layout.contains(dir.filePath("secret/passwords.txt")));
    }

private:
    QTemporaryDir config_;
};

QTEST_GUILESS_MAIN(TestProjectLayout)
#include "test_project_layout.moc"
