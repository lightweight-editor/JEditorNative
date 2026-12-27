#include "core/IntegrationDraft.h"

#include <QtTest>

namespace {

je::AdoptionInputs sides(const QString& base, const QString& left, const QString& right) {
    je::AdoptionInputs inputs;
    inputs.ancestor = inputs.saved = base;
    const auto analysis = je::classifyOverlap(base, left, right);
    for (const auto& segment : analysis.segments) {
        for (bool b : {false, true}) {
            if ((b ? segment.right : segment.left).text != segment.base.text) {
                inputs.parts.append(je::AdoptionPart{{}, b, segment});
            }
        }
    }
    return inputs;
}

using Issue = je::AdoptionIssue;

}  // namespace

class TestIntegrationDraft final : public QObject {
    Q_OBJECT

private slots:
    void preservesLocalAndSelectedEdits() {
        const QString base = QString::fromUtf8("費用😀\nold\nsame\nother\nend\n");
        auto inputs = sides(base, QString(base).replace("old", "new"), QString(base).replace("other", "next"));
        const QString buffer = "my case\n" + base;
        const auto plan = je::planAdoption(inputs, buffer);
        QVERIFY(plan.error.isEmpty());
        QCOMPARE(plan.edits.size(), 2);
        QCOMPARE(plan.edits.first().start, buffer.indexOf("old"));
        QCOMPARE(plan.local.size(), 1);
        QCOMPARE(plan.preview, QString::fromUtf8("my case\n費用😀\nnew\nsame\nnext\nend\n"));
        inputs.parts.removeFirst();
        QCOMPARE(je::planAdoption(inputs, buffer).preview, QString(buffer).replace("other", "next"));
    }

    void insertionRequiresWholeContextLines() {
        for (const auto& base : {QString("x\ny\n"), QString("x\ny")}) {
            const auto inputs = sides(base, QString(base).insert(2, "new\n"), base);
            const auto changed = je::planAdoption(inputs, "prefix " + base);
            QCOMPARE(changed.regions.first().issue, Issue::LocalOverlap);
            QVERIFY(changed.edits.isEmpty());
            const auto suffix = je::planAdoption(inputs, "x\ny suffix");
            QCOMPARE(suffix.regions.first().issue, Issue::LocalOverlap);
            QVERIFY(suffix.edits.isEmpty());
            const auto shifted = je::planAdoption(inputs, "extra\n" + base);
            QCOMPARE(shifted.regions.first().issue, Issue::Ready);
            QCOMPARE(shifted.preview, "extra\nx\nnew\n" + base.mid(2));
        }
    }

    void reviewDistinguishesChangesBesideManualText() {
        const QString base = "top\nold\ntail\n";
        const auto input = sides(base, "top\nfirst\ntail\n", "top\nsecond\ntail\n");
        const auto conflict = je::planAdoption(input, base);
        QCOMPARE(conflict.regions.size(), 1);
        const auto resolution = conflict.regions.first().resolve("kept\n");
        const auto plan = je::planAdoption(input, base, {resolution});
        QCOMPARE(plan.preview, "top\nkept\ntail\n");
        for (const auto& saved : {QString("TOP\nkept\ntail\n"), QString("top\nkept\nTAIL\n"),
                                  QString("top\nextra\nkept\ntail\n"), QString("top\nkept\nextra\ntail\n")}) {
            const auto review = je::reviewAdoption(input, plan, saved, {});
            QVERIFY(!review.exact);
            QCOMPARE(review.differences.size(), 1);
            QVERIFY(review.manual.isEmpty());
        }
        const auto manual = je::reviewAdoption(input, plan, "top\nchanged\ntail\n", {});
        QCOMPARE(manual.manual.size(), 2);
        const auto large = je::reviewAdoption(input, plan, plan.preview + QString("extra\n").repeated(1200), {});
        QVERIFY(!large.exact);
        QVERIFY(large.manual.isEmpty());
        QVERIFY(large.differences.isEmpty());
    }

    void restoringAnAncestorLineIsStillALocalEdit() {
        const QString base = "top\nold\ntail\n";
        auto inputs = sides(base, "top\nagent\ntail\n", base);
        for (const auto& saved : {QString("top\ndisk\ntail\n"), QString("top\ntail\n")}) {
            inputs.saved = saved;
            const auto plan = je::planAdoption(inputs, base);
            QVERIFY(plan.edits.isEmpty());
            QCOMPARE(plan.regions.first().issue, Issue::LocalOverlap);
            QVERIFY(plan.regions.first().conflict());
            const auto resolution = plan.regions.first().resolve("both\n");
            QCOMPARE(je::planAdoption(inputs, base, {resolution}).preview, "top\nboth\ntail\n");
        }
        inputs.saved = "top\ndeleted\nold\ntail\n";
        QCOMPARE(je::planAdoption(inputs, base).preview, "top\nagent\ntail\n");
        const QString gap = "top\ntail\n";
        auto insertion = sides(gap, base, gap);
        insertion.saved = "top\nremoved\ntail\n";
        const auto reverted = je::planAdoption(insertion, gap);
        QVERIFY(reverted.edits.isEmpty());
        QCOMPARE(reverted.regions.first().issue, Issue::LocalOverlap);
    }

    void rejectsRepeatedContextAndMissingAnchors() {
        const QString base = "x\nbefore\nold\nafter\nbetween\nbefore\nold\nafter\ny\n";
        const auto inputs = sides(base, QString(base).replace(base.indexOf("old"), 3, "new"), base);
        const auto repeated = je::planAdoption(inputs, base);
        QCOMPARE(repeated.regions.first().issue, Issue::Ambiguous);
        QVERIFY(repeated.edits.isEmpty());
        const auto insertion = sides(base, QString(base).insert(base.indexOf("old"), "added\n"), base);
        QCOMPARE(je::planAdoption(insertion, base).regions.first().issue, Issue::Ambiguous);
        const QString original = "first\nold\nlast\n";
        auto lost = sides(original, "first\nnew\nlast\n", original);
        lost.saved = "first\nreplacement\nlast\n";
        const auto plan = je::planAdoption(lost, lost.saved);
        QCOMPARE(plan.regions.first().issue, Issue::Missing);
        QVERIFY(plan.edits.isEmpty());
    }

    void samePointInsertionIsManualOrAlreadyPresent() {
        const QString base = "a\nb\n";
        const QString left = "a\nleft\nb\n", right = "a\nright\nb\n";
        const auto inputs = sides(base, left, right);
        const auto blocked = je::planAdoption(inputs, base);
        QCOMPARE(blocked.regions.size(), 1);
        const auto& conflict = blocked.regions.first();
        QCOMPARE(conflict.issue, Issue::SameInsertion);
        QCOMPARE(conflict.left, "left\n");
        QCOMPARE(conflict.right, "right\n");
        QVERIFY(blocked.edits.isEmpty());
        auto resolution = conflict.resolve("left\nright\n");
        QCOMPARE(je::planAdoption(inputs, base, {resolution}).preview, "a\nleft\nright\nb\n");
        const auto identical = sides(base, left, left);
        QCOMPARE(je::planAdoption(identical, base).edits.size(), 1);
        const auto done = je::planAdoption(identical, left);
        QCOMPARE(done.regions.first().issue, Issue::Already);
        QVERIFY(done.edits.isEmpty());
        const auto local = je::planAdoption(identical, "a\nmine\nb\n");
        QCOMPARE(local.regions.first().issue, Issue::LocalOverlap);
        QVERIFY(local.edits.isEmpty());
    }

    void adjacentDeletesBlockTheEntireFileUntilReviewed() {
        const QString base = "top\nb\nc\nd\ne\nlast\n";
        auto inputs = sides(base, "top\nc\nd\nE\nlast\n", "top\nb\nd\ne\nlast\n");
        auto plan = je::planAdoption(inputs, base);
        QCOMPARE(plan.regions.size(), 2);
        const auto& region = plan.regions.first();
        QCOMPARE(region.issue, Issue::Adjacent);
        QCOMPARE(region.left, "c\n");
        QCOMPARE(region.right, "b\n");
        QVERIFY(plan.edits.isEmpty());
        QCOMPARE(plan.preview, base);
        const auto manual = region.resolve("both\n");
        const auto resolved = je::planAdoption(inputs, base, {manual});
        QCOMPARE(resolved.edits.size(), 2);
        QCOMPARE(resolved.preview, "top\nboth\nd\nE\nlast\n");
        const auto skipped = je::planAdoption(inputs, base, {region.resolve(std::nullopt)});
        QCOMPARE(skipped.preview, "top\nb\nc\nd\nE\nlast\n");
        inputs.parts.removeLast();
        QVERIFY(je::planAdoption(inputs, base, {manual}).edits.isEmpty());
    }

    void overlappingAndLocallyChangedRegions() {
        const QString base = "head\na\nb\nc\ntail\n";
        const auto inputs = sides(base, "head\nc\ntail\n", "head\na\ntail\n");
        auto blocked = je::planAdoption(inputs, base);
        QCOMPARE(blocked.regions.first().issue, Issue::Overlap);
        QVERIFY(blocked.edits.isEmpty());
        const auto local = sides(base, "head\na\nB\nc\ntail\n", base);
        const auto clash = je::planAdoption(local, "head\na\nmine\nc\ntail\n");
        QCOMPARE(clash.regions.first().issue, Issue::LocalOverlap);
        QVERIFY(clash.edits.isEmpty());
        QCOMPARE(clash.regions.first().left, "B\n");
        QCOMPARE(clash.regions.first().right, "b\n");
        auto onlyA = sides(base, "head\na\nB\nc\ntail\n", "head\na\nC\nc\ntail\n");
        onlyA.parts.removeLast();
        const auto options = je::planAdoption(onlyA, "head\na\nmine\nc\ntail\n");
        QCOMPARE(options.regions.first().right, "C\n");
        QCOMPARE(options.regions.first().edit.before, "mine\n");
        const auto manual = clash.regions.first().resolve("mine\nB\n");
        const auto accepted = je::planAdoption(local, "head\na\nmine\nc\ntail\n", {manual});
        QCOMPARE(accepted.preview, "head\na\nmine\nB\nc\ntail\n");
        const auto lostContext = je::planAdoption(local, "head\nnew\nmine\nc\ntail\n", {manual});
        QVERIFY(lostContext.edits.isEmpty());
    }

    void preservesEndOfFileAndSupportsGapAtEitherEnd() {
        const QString original = "one\ntwo";
        const auto inputs = sides(original, "one\nTWO\n", original);
        QCOMPARE(je::planAdoption(inputs, original).preview, "one\nTWO");
        const QString terminated = original + "\n";
        const auto withEdges = sides(terminated, "front\none\ntwo\n", "one\ntwo\nback\n");
        QCOMPARE(je::planAdoption(withEdges, terminated).preview, "front\none\ntwo\nback\n");
    }

    void rejectsInvalidEditsAndBoundedInputs() {
        const QString text = "alpha\nbeta\n";
        const je::AdoptionEdit first{0, "alpha", "A"};
        QVERIFY(je::validAdoptionEdits(text, {first}));
        QVERIFY(!je::validAdoptionEdits(text, {{10, "\n", ""}}));
        QVERIFY(!je::validAdoptionEdits(text, {{11, "", "tail"}}));
        QVERIFY(!je::validAdoptionEdits(text, {{10, "\n", QString(50000, u'\n')}}));
        QVERIFY(!je::validAdoptionEdits(text, {first, {2, "pha", "B"}}));
        QVERIFY(!je::validAdoptionEdits(text, {first, {6, "stale", "B"}}));
        QVERIFY(!je::validAdoptionEdits(text, {{-1, "", "bad"}}));
        QVERIFY(!je::validAdoptionEdits(text, {{200, "", "bad"}}));
        QVERIFY(!je::validAdoptionEdits(text, {{0, "", "a"}, {0, "", "b"}}));
        const QString huge(je::kAdoptionBytes + 1, u'a');
        const auto inputs = sides(text, "one\nbeta\n", text);
        QVERIFY(!je::planAdoption(inputs, huge).error.isEmpty());
        auto tooMany = inputs;
        tooMany.parts.fill(inputs.parts.first(), je::kAdoptionChanges + 1);
        QVERIFY(!je::planAdoption(tooMany, text).error.isEmpty());
        QList<je::ChangeRef> files;
        for (int i = 0; i < je::kAdoptionFiles; ++i) {
            je::ChangeRef ref{};
            ref.path = QString::number(i);
            files.append(ref);
        }
        QVERIFY(je::validAdoptionSelection(files));
        je::ChangeRef extra{};
        extra.path = "too-many";
        files.append(extra);
        QVERIFY(!je::validAdoptionSelection(files));
    }
};

QTEST_GUILESS_MAIN(TestIntegrationDraft)
#include "test_integration_draft.moc"
