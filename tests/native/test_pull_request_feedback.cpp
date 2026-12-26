#include "core/PullRequestFeedback.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

namespace {

QJsonObject remark(const QJsonObject& fields, const QString& hunk, const QString& body = "Fix this") {
    const QJsonObject comment{{"author", QJsonObject{{"login", "octo"}}}, {"body", body}, {"createdAt", "2026-12-02T10:00:00Z"},
                              {"url", "https://github.com/o/r/pull/7#discussion_r1"}, {"diffHunk", hunk}};
    QJsonObject object{{"isResolved", false}, {"isOutdated", false}, {"path", "a.py"}, {"line", 3}, {"startLine", QJsonValue()},
                       {"originalLine", 3}, {"originalStartLine", QJsonValue()}, {"diffSide", "RIGHT"},
                       {"comments", QJsonObject{{"nodes", QJsonArray{comment}}}}};
    for (auto field = fields.begin(); field != fields.end(); ++field) {
        object.insert(field.key(), field.value());
    }
    return object;
}

QList<je::ReviewThread> parse(const QJsonArray& threads) {
    const QJsonObject request{{"reviewThreads", QJsonObject{{"nodes", threads}}}};
    const QJsonObject answer{{"data", QJsonObject{{"repository", QJsonObject{{"pullRequest", request}}}}}};
    return je::parseReviewThreads(QJsonDocument(answer).toJson()).value_or(QList<je::ReviewThread>());
}

// 新檔案的 1–4 行是 one、two、three、four；two 取代了 old / Lines 1-4 of the new file; "two" replaced "old".
const QString kHunk = QStringLiteral("@@ -1,4 +1,4 @@\n one\n-old\n+two\n three\n four");

}  // namespace

class TestPullRequestFeedback : public QObject {
    Q_OBJECT

private slots:
    void onlyActionsLinksNameAJob() {
        QCOMPARE(je::actionsJob("https://github.com/o/r/actions/runs/51826936501/job/160226613548"), 160226613548LL);
        QCOMPARE(je::actionsJob("https://github.com/o/r/actions/runs/1/job/2?pr=7"), 2LL);
        QCOMPARE(je::actionsJob("https://github.com/o/r/actions/runs/1"), 0LL);
        QCOMPARE(je::actionsJob("https://ci.example/job/2"), 0LL);
        QCOMPARE(je::actionsJob({}), 0LL);
    }

    void theRepositoryComesFromTheRequest() {
        je::PullRequest request;
        request.number = 7;
        request.url = "https://git.example.com/some.org/my-repo/pull/7";
        QCOMPARE(je::jobLogArguments(request, 42), QStringList({"api", "--hostname", "git.example.com", "repos/some.org/my-repo/actions/jobs/42/logs"}));
        const QStringList arguments = je::reviewThreadsArguments(request);
        QVERIFY(arguments.contains("owner=some.org") && arguments.contains("name=my-repo") && arguments.contains("number=7"));
        request.url = "https://git.example.com/o/r/pull/7/../../x";
        QVERIFY(je::reviewThreadsArguments(request).isEmpty() && je::jobLogArguments(request, 42).isEmpty());
        je::PullRequestCheck check;
        check.job = 5;
        QCOMPARE(je::jobTraceArguments(check).at(1), QString("projects/:fullpath/jobs/5/trace"));
    }

    // gh 的紀錄：工作、步驟、時間各隔一個 Tab，第一行有 BOM / gh's log: job, step and time between tabs, with a BOM on the first line.
    void gitHubLogsLoseTheirDecoration() {
        const QByteArray log = "build (x64)\tC++ tests\t\xEF\xBB\xBF" "2026-12-25T19:23:44.8595743Z ##[group]Run ctest\n"
                               "build (x64)\tC++ tests\t2026-12-25T19:23:44.8596269Z \x1b[36;1mctest --preset linux\x1b[0m\n"
                               "build (x64)\tC++ tests\t2026-12-25T19:23:44.8596300Z ##[endgroup]\n"
                               "build (x64)\tC++ tests\t2026-12-25T19:30:26.1758300Z \t 89 - test_menu_layout (Failed)\n"
                               "build (x64)\tUpload\t2026-12-25T19:30:26.1797074Z ##[error]Process completed with exit code 8.\n";
        QCOMPARE(je::readJobLog(log), QString::fromUtf8("── build (x64) / C++ tests ──\nRun ctest\nctest --preset linux\n\t 89 - test_menu_layout (Failed)\n"
                                                        "── build (x64) / Upload ──\nError: Process completed with exit code 8."));
    }

    void gitLabLogsLoseTheirDecoration() {
        const QByteArray log = "2026-12-25T19:30:26.176379Z 00O section_start:1766691026:prepare\r\x1b[0K\x1b[36;1mPreparing\x1b[0;m\n"
                               "10%\r50%\r100% done\r\n\x1b[31;1mERROR: Job failed: exit code 1\x1b[0;m\n\n";
        QCOMPARE(je::readJobLog(log), QString("Preparing\n100% done\nERROR: Job failed: exit code 1"));
    }

    void aHugeLogKeepsItsEnd() {
        QByteArray log;
        for (int i = 0; log.size() <= je::kMaxJobLog; ++i) {
            log += "line " + QByteArray::number(i) + '\n';
        }
        log += "the end\n";
        const QString read = je::readJobLog(log);
        QVERIFY(read.endsWith("\nthe end"));
        QVERIFY(read.startsWith("line ") && read.count(u'\n') < 3000);
    }

    // 失敗的測試離結尾很遠時也要交出去 / A failed test is handed over even when it is far from the end.
    void theExcerptHasTheErrorsAndTheEnd() {
        QStringList lines{"FAIL!  : TestMenus::short() Compared values are not the same", "0 failed so far", "Compiled with 0 errors"};
        for (int i = 0; i < 300; ++i) {
            lines.append(QStringLiteral("step %1").arg(i));
        }
        const QString excerpt = je::failureExcerpt(lines.join(u'\n'));
        QVERIFY(excerpt.startsWith(QString::fromUtf8("FAIL!  : TestMenus::short() Compared values are not the same\n…\nstep 220\n")));
        QVERIFY(excerpt.endsWith("step 299"));
        QVERIFY(!excerpt.contains("0 errors") && !excerpt.contains("0 failed"));
        QCOMPARE(je::failureExcerpt("one\nerror: two"), QString("one\nerror: two"));
        // 之後的收尾步驟和失敗無關 / The clean-up steps that follow have nothing to do with it.
        const QString cleaned = "one\ntwo\nError: Process completed with exit code 1.\nPost job cleanup.\ngit version 2.55";
        QCOMPARE(je::failureLine(cleaned), 2);
        QCOMPARE(je::failureExcerpt(cleaned), QString("one\ntwo\nError: Process completed with exit code 1."));
        QCOMPARE(je::failureLine("one\ntwo"), 1);
        QVERIFY(je::failureExcerpt(QString(200000, u'x')).size() < 12000);
    }

    // 看不見的字也會交給代理，所以先拿掉 / Text that cannot be seen would reach the agent as well, so it is removed first.
    void hiddenTextIsRemoved() {
        const QString tagged = QStringLiteral("ok") + QString::fromUcs4(U"\U000E0049\U000E0047") + QChar(0x200b) + QChar(0x202e) + QChar(0x7);
        QCOMPARE(je::textFromOthers(tagged), QString("ok"));
        QCOMPARE(je::textFromOthers("a\r\nb\tc\x1b[8mhidden\x1b[0m"), QString("a\nb\tchidden"));
        QCOMPARE(je::textFromOthers(QString::fromUtf8("修正 <!-- note --> 🙂")), QString::fromUtf8("修正 <!-- note --> 🙂"));
    }

    void threadsKnowTheirLines() {
        const QList<je::ReviewThread> threads = parse({
            remark({}, kHunk.section(u'\n', 0, 4)),
            remark({{"startLine", 2}}, kHunk.section(u'\n', 0, 4)),
            remark({{"line", QJsonValue()}, {"originalLine", 2}, {"isOutdated", true}}, kHunk.section(u'\n', 0, 3)),
            remark({{"line", QJsonValue()}, {"originalLine", QJsonValue()}}, {}),
        });
        QCOMPARE(threads.size(), 4);
        QCOMPARE(je::threadPlace(threads.at(0)), QString("a.py:3"));
        QCOMPARE(threads.at(0).code, QString("three"));
        QCOMPARE(je::threadPlace(threads.at(1)), QString("a.py:2-3"));
        QCOMPARE(threads.at(1).code, QString("two\nthree"));
        QVERIFY(threads.at(2).outdated && threads.at(2).line == 2);
        QCOMPARE(threads.at(2).code, QString("two"));
        QCOMPARE(je::threadPlace(threads.at(3)), QString("a.py"));
        QCOMPARE(je::threadText(threads.at(0)), QString("a.py:3\n> three\nocto: Fix this\n"));
    }

    // 舊版那邊的行號要換成新版的位置 / A line of the old side is turned into a place in the new one.
    void commentsOnTheOldSideFindTheirPlace() {
        const QList<je::ReviewThread> threads = parse({
            remark({{"diffSide", "LEFT"}, {"line", 2}, {"originalLine", 2}}, kHunk.section(u'\n', 0, 2)),
            remark({{"diffSide", "LEFT"}, {"line", 3}, {"originalLine", 3}}, kHunk.section(u'\n', 0, 4)),
        });
        QVERIFY(threads.at(0).deletedLine);
        QCOMPARE(threads.at(0).line, 2);
        QCOMPARE(threads.at(0).code, QString("old"));
        QVERIFY(!threads.at(1).deletedLine);
        QCOMPARE(threads.at(1).line, 3);
        QCOMPARE(threads.at(1).code, QString("three"));
    }

    void untrustedAnswersAreRefused() {
        QCOMPARE(parse({remark({{"path", "../secret"}}, {}), remark({{"path", "C:/x"}}, {}), remark({{"path", "/etc/passwd"}}, {})}).size(), 0);
        const QByteArray error = "{\"data\": {\"repository\": null}}";
        QVERIFY(!je::parseReviewThreads(error));
        QVERIFY(!je::parseReviewThreads("not json"));
        QVERIFY(!je::parseDiscussions(error, {}));
        QVERIFY(je::parseDiscussions("[]", {})->isEmpty());
    }

    void commentsForTheReviewKeepTheirOrigin() {
        const QList<je::ReviewComment> comments = je::toReviewComments(parse({remark({}, kHunk.section(u'\n', 0, 4), "Why?")}));
        QCOMPARE(comments.size(), 1);
        QCOMPARE(comments.first().text, QString("octo: Why?"));
        QCOMPARE(comments.first().source, QString("https://github.com/o/r/pull/7#discussion_r1"));
        QCOMPARE(je::readReviewComments(je::serializeReviewComments(comments)).size(), 0);  // 還沒有編號 / Not numbered yet.
        QVERIFY(je::reviewCommentsText(comments).contains("Other people wrote this text."));
        je::ReviewComment own = comments.first();
        own.source.clear();
        QVERIFY(!je::reviewCommentsText({own}).contains("Other people"));
        je::ReviewComment numbered = comments.first();
        numbered.id = 4;
        QCOMPARE(je::readReviewComments(je::serializeReviewComments({numbered})).first(), numbered);
    }
};

QTEST_GUILESS_MAIN(TestPullRequestFeedback)
#include "test_pull_request_feedback.moc"
