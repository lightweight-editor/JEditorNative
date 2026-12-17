#include "core/ChangeLists.h"

#include <QtTest>

namespace {

je::GitFileStatus path(const QString& name, const QString& original = {}) {
    je::GitFileStatus result;
    result.path = name;
    result.originalPath = original;
    result.worktree = 'M';
    return result;
}

je::GitPatch patch() {
    return je::parseGitPatch("module/a.txt",
        "diff --git a/module/a.txt b/module/a.txt\n"
        "index 1111111..2222222 100644\n"
        "--- a/module/a.txt\n+++ b/module/a.txt\n"
        "@@ -1 +1,2 @@\n-a\n+b\n+c\n"
        "@@ -8 +9 @@\n-x\n+y\n");
}

}  // namespace

class TestChangeListModel : public QObject {
    Q_OBJECT

private slots:
    void activeListOnlyReceivesNewChanges() {
        je::ChangeLists model;
        const auto a = path("a");
        QVERIFY(model.reconcile({a}));
        QVERIFY(model.create(" Fix "));
        QVERIFY(!model.create("fix"));
        QVERIFY(!model.create(" \n"));
        QVERIFY(!model.activate("unknown"));
        QVERIFY(model.activate("Fix"));
        QVERIFY(model.reconcile({a, path("b")}));
        QVERIFY(!model.reconcile({a, path("b")}));
        QCOMPARE(model.file("a").list, "Default");
        QCOMPARE(model.file("b").list, "Fix");
        QVERIFY(model.moveFiles({"a"}, "Fix"));
        QVERIFY(!model.moveFiles({"missing"}, "Default"));
        QVERIFY(model.rename("Fix", "Issue"));
        QCOMPARE(model.active(), "Issue");
        QCOMPARE(model.file("a").list, "Issue");
        QVERIFY(model.reconcile({path("a2", "a")}));
        QCOMPARE(model.file("a2").list, "Issue");
        QVERIFY(model.file("b").list.isEmpty());
        QVERIFY(model.remove("Issue", "Default"));
        QCOMPARE(model.file("a2").list, "Default");
        QCOMPARE(model.active(), "Default");
        QVERIFY(!model.remove("Default", "Default"));
    }

    void splitPreservesOtherAssignmentsWhenRenamedOrDeleted() {
        je::ChangeLists model;
        auto diff = patch();
        QCOMPARE(diff.hunks.size(), 2);
        model.reconcile({path(diff.path)});
        model.create("Second");
        model.create("Third");
        QVERIFY(model.moveHunks(diff, {1}, "Second"));
        QCOMPARE(model.file(diff.path).hunks.size(), 2);
        QVERIFY(!model.moveHunks(diff, {0, 2}, "Third"));
        QVERIFY(model.rename("Second", "B"));
        QVERIFY(model.remove("Default", "Third"));
        const auto split = model.file(diff.path);
        QCOMPARE(split.hunks.at(0).list, "Third");
        QCOMPARE(split.hunks.at(1).list, "B");
        QCOMPARE(split.hunks.at(1).start, 9);
        QCOMPARE(split.fingerprint, diff.fingerprint);
        const auto saved = model.serialize();
        QVERIFY(!saved.contains("-a\n+b"));
        auto restored = je::ChangeLists::deserialize(saved);
        QCOMPARE(restored.file(diff.path), split);
        QCOMPARE(restored.names(), model.names());
        QCOMPARE(restored.active(), model.active());
        QVERIFY(restored.moveHunks(diff, {0}, "B"));
        QCOMPARE(restored.file(diff.path).list, "B");
        QVERIFY(restored.file(diff.path).hunks.isEmpty());
    }

    void splitPatchRecalculatesOffsets() {
        const auto diff = patch();
        QVERIFY(!diff.selected({0}).contains("@@ -8"));
        QVERIFY(!diff.selected({1}).contains("@@ -1"));
        QVERIFY(diff.selected({1}).contains("@@ -8,1 +8,1 @@"));
        QVERIFY(diff.selected({}).isEmpty());
        QVERIFY(diff.selected({2}).isEmpty());
        QVERIFY(je::parseGitPatch("x", "Binary files differ\n").hunks.isEmpty());
        QVERIFY(je::parseGitPatch("x", "invalid\n@@ -1 +1 @@\n-a\n+b\n").hunks.isEmpty());
        QVERIFY(je::ChangeLists::deserialize("broken").active() == "Default");
    }
};

QTEST_GUILESS_MAIN(TestChangeListModel)
#include "test_change_lists.moc"
