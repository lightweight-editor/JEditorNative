#include "core/UsageSearch.h"
#include "ui/LocationsPanel.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

namespace {

je::LspLocation at(const QString& path, int line, int column, int length) {
    return {path, {{line, column}, {line, column + length}}};
}

}  // namespace

class TestUsageSearch final : public QObject {
    Q_OBJECT

private slots:
    void usesUnsavedBuffersAndPreservesResponseOrder() {
        QTemporaryDir project;
        const auto path = project.filePath("mod.py");
        je::UsageRequest request;
        request.project = je::ProjectLayout(project.path());
        request.buffers.insert(je::pathKey(path), "class Bird:\n    def call(self):\n        count = 2\n"
                                                  "        count += 1\n        return count\nfrom lib import count\n");
        request.locations = {at(path, 4, 15, 5), at(path, 2, 8, 5), at(path, 3, 8, 5),
                             at(path, 5, 16, 5), at(path, 1, 8, 4)};
        std::atomic_bool cancel = false;
        const auto found = je::collectUsages(request, cancel);
        QCOMPARE(found.items.size(), 5);
        QCOMPARE(found.items[0].preview, QString("return count"));
        QCOMPARE(found.items[0].container, QString("Bird.call"));
        QCOMPARE(found.items[0].kind, je::UsageKind::Read);
        QCOMPARE(found.items[1].kind, je::UsageKind::Write);
        QCOMPARE(found.items[2].kind, je::UsageKind::ReadWrite);
        QCOMPARE(found.items[3].kind, je::UsageKind::Import);
        QCOMPARE(found.items[4].kind, je::UsageKind::Declaration);
        cancel.store(true);
        QVERIFY(je::collectUsages(request, cancel).items.isEmpty());
    }

    void filtersProjectCurrentAndOpenFilesAndBoundsDiskPreviews() {
        QTemporaryDir project;
        je::UsageRequest request;
        request.project = je::ProjectLayout(project.path());
        request.currentPath = project.filePath("source.py");
        const auto other = project.filePath("lib.py");
        const auto external = project.path() + "-other/f.py";
        QFile file(other);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(190000, 'x') + "needle == 4\n");
        file.close();
        request.locations = {at(request.currentPath, 0, 0, 1), at(other, 0, 190000, 6), at(external, 0, 0, 1)};
        request.buffers.insert(je::pathKey(external), "text");
        std::atomic_bool cancel = false;
        request.scope = je::UsageRequest::Scope::Project;
        const auto found = je::collectUsages(request, cancel);
        QCOMPARE(found.items.size(), 2);
        QVERIFY(found.items[1].preview.contains("needle"));
        QVERIFY(found.items[1].preview.size() <= 202);
        QCOMPARE(found.items[1].kind, je::UsageKind::Read);
        QCOMPARE(found.items[1].column, 190000);
        request.scope = je::UsageRequest::Scope::CurrentFile;
        QCOMPARE(je::collectUsages(request, cancel).items.first().path, request.currentPath);
        request.scope = je::UsageRequest::Scope::OpenFiles;
        QCOMPARE(je::collectUsages(request, cancel).items.first().path, external);
    }

    void projectScopeIncludesTheAttachedTreeAndRespectsExclusions() {
        QTemporaryDir dir;
        je::UsageRequest request;
        request.project = je::ProjectLayout(dir.filePath("app"));
        QVERIFY(request.project.mark(dir.filePath("library"), je::FolderRole::Content));
        QVERIFY(request.project.mark(dir.filePath("library/out"), je::FolderRole::Excluded));
        request.scope = je::UsageRequest::Scope::Project;
        for (const auto& path : {"app/run.py", "library/tools.py", "library/out/x.py", "other/tools.py"}) {
            request.locations.append(at(dir.filePath(path), 0, 0, 1));
            request.buffers.insert(je::pathKey(dir.filePath(path)), "x");
        }
        std::atomic_bool cancel = false;
        const auto found = je::collectUsages(request, cancel);
        QCOMPARE(found.items.size(), 2);
        QCOMPARE(found.items.first().path, dir.filePath("app/run.py"));
        QCOMPARE(found.items.last().path, dir.filePath("library/tools.py"));
    }

    void cancelledRequestsCannotReplaceNewerServerResults() {
        je::UsageSearch job(this);
        je::UsageRequest request;
        QTemporaryDir project;
        const auto path = project.filePath("new.py");
        request.buffers.insert(je::pathKey(path), "name = 1\n");
        bool stale = false;
        job.start(request, [&](const je::UsageResults&) { stale = true; });
        request.response = QJsonArray{QJsonObject{{"uri", je::pathToUri(path)}, {"range", je::toJson(at(path, 0, 0, 4).range)}}};
        QString preview;
        job.start(request, [&](const je::UsageResults& rows) {
            if (rows.items.size() == 1) {
                preview = rows.items.first().preview;
            }
        });
        QTRY_COMPARE(preview, QString("name = 1"));
        QVERIFY(!stale);
    }

    void treeShortcutsGroupFilterAndExcludeWithoutLosingTheJumpTarget() {
        je::LocationsPanel panel;
        panel.enableUsageTools();
        panel.setLocations("name", {{"/p/lib/mod.py", 1, 4, 4, "name = 3", je::UsageKind::Write, "f"},
                                    {"/p/lib/mod.py", 2, 8, 4, "return name", je::UsageKind::Read, "f"}},
                           "/p");
        auto* tree = panel.findChild<QTreeWidget*>();
        QCOMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
        QTest::keyClick(tree, Qt::Key_W, Qt::ControlModifier);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
        QTest::keyClick(tree, Qt::Key_D, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(tree->topLevelItem(0)->text(0), QString("lib"));
        QTreeWidgetItem* row = tree->topLevelItem(0)->child(0)->child(0);
        QVERIFY(row);
        tree->setCurrentItem(row);
        QSignalSpy jump(&panel, &je::LocationsPanel::locationActivated);
        QTest::keyClick(tree, Qt::Key_Delete);
        emit tree->itemActivated(row, 0);
        QCOMPARE(jump.size(), 0);
        QTest::keyClick(tree, Qt::Key_Insert);
        emit tree->itemActivated(row, 0);
        QCOMPARE(jump.size(), 1);
        QCOMPARE(jump.first().at(1).toInt(), 2);
        QCOMPARE(jump.first().at(2).toInt(), 8);
    }
};

QTEST_MAIN(TestUsageSearch)
#include "test_usage_search.moc"
