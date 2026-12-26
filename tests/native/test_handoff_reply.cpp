#include "core/ReplyChecklist.h"

#include <QtTest>
#include <barrier>
#include <thread>

using namespace je;

class TestHandoffReply : public QObject {
    Q_OBJECT

    const HandoffPackage original{.id = "list", .items = {
        {.id = "1", .kind = PackageItem::Comment, .path = "a.py", .line = 4, .lines = 1, .text = "private"},
        {.id = "2", .kind = PackageItem::Criterion, .text = "limit"},
        {.id = "3", .kind = PackageItem::Test, .node = "t.py::test_cap[7]"}}};
    const ReplySheet first{.id = "a", .source = reference(original), .items = {
        {.id = "2", .state = ReplyState::Clarify, .note = "which limit?"},
        {.id = "3", .state = ReplyState::Changed, .node = "t.py::test_cap[7]", .observation = "passed"}}};

private slots:
    void roundTrip() {
        const auto bytes = encodeReply(first);
        QVERIFY(!bytes.contains("private"));
        const auto read = decodeReply(bytes);
        QVERIFY2(read.sheet, qPrintable(read.error));
        QVERIFY(*read.sheet == first);
        const auto rows = compareReplies(original, {first, first});
        QCOMPARE(rows.size(), 3);
        QVERIFY(rows.first().answers.isEmpty());
        QCOMPARE(rows.last().answers.size(), 1);
        QVERIFY(!rows.last().conflict);
        auto changed = original;
        changed.items.last().node = "t.py::test_cap[8]";
        QVERIFY(!replyMismatch(changed, first).isEmpty());
        changed.id = "new";
        QVERIFY(!replyMismatch(changed, first).isEmpty());
        auto orphan = first;
        orphan.items.last().id = "4";
        QVERIFY(replyMismatch(original, orphan).contains("4"));
        QVERIFY(compareReplies(original, {orphan}).at(1).answers.isEmpty());
    }

    void rejectPermissions() {
        const auto bytes = encodeReply(first);
        for (const auto& key : {"command", "session", "id", "accepted", "terminal", "output"}) {
            QVERIFY(!decodeReply(QByteArray(bytes).replace("\"node\"", QByteArray("\"") + key + "\":1,\"node\"")).sheet);
        }
        for (const auto& bad : {"../t.py", "/t.py", "x\u202e.py", "C:/t.py"}) {
            QVERIFY(!decodeReply(QByteArray(bytes).replace("t.py", bad)).sheet);
        }
        auto sheet = first;
        sheet.items.append(first.items.first());
        QVERIFY(!decodeReply(encodeReply(sheet)).sheet);
        QVERIFY(!decodeReply(QByteArray(HandoffPackage::kMaxBytes, ' ') + bytes).sheet);
        sheet = first;
        sheet.items.last().path = "test.py";
        QVERIFY(!decodeReply(encodeReply(sheet)).sheet);
        sheet.items.last().line = 2;
        sheet.items.last().lines = 1;
        QVERIFY(decodeReply(encodeReply(sheet)).sheet);
    }

    void independentCorrections() {
        auto b = first;
        b.id = "b";
        b.previous = first.id;
        auto c = b;
        c.id = "c";
        c.items.last().state = ReplyState::Blocked;
        const auto rows = compareReplies(original, {first, b, c});
        QVERIFY(compareReplies(original, {c, first, b}) == rows);
        QVERIFY(rows.last().conflict);
        QVERIFY(rows.last().answers.first().superseded);
        QVERIFY(compareReplies(original, {c}).last().answers.first().missing);
        c.id = b.id;
        QVERIFY(compareReplies(original, {c, b}).last().answers.first().collision);
        b.previous = "a";
        auto a = first;
        a.previous = "b";
        QVERIFY(!revisionError({a, b}).isEmpty());
        b.source.id = "other";
        QVERIFY(!revisionError({first, b}).isEmpty());
    }

    void renumbered() {
        auto updated = original;
        updated.items.removeFirst();
        updated.items.first().id = "1";
        updated.items.append({.id = "4", .kind = PackageItem::Criterion, .text = "limit"});
        const auto candidates = versionCandidates(original, updated);
        QCOMPARE(candidates.value("2").size(), 2);
        QVERIFY(candidates.value("1").isEmpty());
        QVERIFY(candidates.value("2").first().same);
        QVERIFY(candidates.value("2").first().moved);
    }

    void simultaneousCopiesNeverReplaceTheWinner() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto bytes = encodeReply(first);
        auto other = first;
        other.id = "other";
        const auto second = encodeReply(other);
        for (int i = 0; i < 8; ++i) {
            const auto path = dir.filePath(QString::number(i) + ".json");
            std::barrier start(2);
            QString error;
            std::thread writer([&] {
                start.arrive_and_wait();
                error = saveNewCopy(path, bytes);
            });
            start.arrive_and_wait();
            const auto otherError = saveNewCopy(path, second);
            writer.join();
            QVERIFY(error.isEmpty() != otherError.isEmpty());
            QCOMPARE(readCopy(path), error.isEmpty() ? bytes : second);
        }
    }

    void checklist() {
        ReplyChecklist progress{.source = reference(original), .next = reference(original),
                                .replies = {reference(first)}, .pairs = {{"2", "3"}}, .pending = {{"2", "limit?"}},
                                .selected = "2", .filter = 1};
        const auto bytes = encodeChecklist(progress);
        QVERIFY(!bytes.contains("limit?"));
        QVERIFY(!bytes.contains("passed"));
        const auto read = decodeChecklist(encodeChecklist(progress, true));
        QVERIFY(read && *read == progress);
        QVERIFY(!checklistMatches(*read, original, &original));
        progress.pairs["2"] = "2";
        QVERIFY(checklistMatches(progress, original, &original));
        progress.pending.insert("removed", "missing");
        QVERIFY(!checklistMatches(progress, original, &original));
        QVERIFY(!decodeChecklist(QByteArray(bytes).replace("\"filter\"", "\"session\":1,\"filter\"")));
        QTemporaryDir dir;
        const auto path = dir.filePath("progress.json");
        QVERIFY(saveNewCopy(path, bytes).isEmpty());
        QVERIFY(!saveNewCopy(path, encodeReply(first)).isEmpty());
        QCOMPARE(readCopy(path), bytes);
    }
};

QTEST_GUILESS_MAIN(TestHandoffReply)
#include "test_handoff_reply.moc"
