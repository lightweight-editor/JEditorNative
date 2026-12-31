// 方案還剩多少：Claude Code 與 Codex 自己留下的、問 Antigravity 得來的，以及哪些還算數。
// What is left of the plans: what Claude Code and Codex note themselves, what Antigravity answers, and which of it still counts.
#include "core/AgentLimitWatch.h"
#include "core/AgentLimits.h"
#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 20000;
constexpr int kFiveHours = 300;
constexpr int kSevenDays = 10080;

void write(const QString& path, const QByteArray& content) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray json(const QJsonObject& object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray codexLine(const QDateTime& time, double used, const QDateTime& resets, const QJsonValue& name = QJsonValue::Null) {
    const QJsonObject primary{{"used_percent", used}, {"window_minutes", kSevenDays}, {"resets_at", resets.toSecsSinceEpoch()}};
    return json({{"timestamp", time.toUTC().toString(Qt::ISODateWithMs)}, {"type", "event_msg"},
                 {"payload", QJsonObject{{"type", "token_count"}, {"rate_limits", QJsonObject{{"limit_name", name}, {"primary", primary}, {"secondary", QJsonValue::Null}}}}}}) + '\n';
}

QByteArray claudeState(const QDateTime& seen, const QJsonValue& fiveHours, const QDateTime& resets) {
    const QJsonObject week{{"utilization", 41}, {"utilization_precise", 41.5}, {"resets_at", resets.toUTC().toString(Qt::ISODateWithMs)}};
    return json({{"oauthAccount", QJsonObject{{"emailAddress", "someone@example.invalid"}}},
                 {"cachedUsageUtilization", QJsonObject{{"fetchedAtMs", seen.toMSecsSinceEpoch()}, {"utilization", QJsonObject{{"five_hour", fiveHours}, {"seven_day", week}, {"seven_day_opus", QJsonValue::Null}}}}}});
}

QJsonObject bucket(const char* window, double left, const QString& resets, bool disabled = false) {
    return {{"id", window}, {"name", window}, {"window", window}, {"remaining_fraction", left}, {"reset_time", resets}, {"disabled", disabled}};
}

QByteArray antigravityAnswer(const QDateTime& resets) {
    const QString at = resets.toUTC().toString(Qt::ISODate);
    const QJsonArray groups{QJsonObject{{"name", "Gemini models"}, {"buckets", QJsonArray{bucket("weekly", 0.25, at), bucket("5h", 1, "1970-01-01T00:00:00Z")}}},
                            QJsonObject{{"name", "Other models"}, {"buckets", QJsonArray{bucket("weekly", 1, at, true), bucket("monthly", 0.5, at)}}}};
    return json({{"status", "SUCCESS"}, {"command", QJsonObject{{"name", "usage"}, {"data", QJsonObject{{"groups", groups}}}}}});
}

}  // namespace

class TestAgentLimits : public QObject {
    Q_OBJECT

private slots:
    void init() {
        je::openSettings()->clear();
        QFile::remove(QDir(je::configDirectory()).filePath(je::kAntigravityLimitsFile));
    }

    void onlyLimitsThatStillCountAreShown() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QDateTime later = now.addSecs(3600);
        const auto limit = [&](const char* agent, int minutes, double used, const QDateTime& resets, int secondsAgo, const char* pool = "") {
            return je::AgentLimit{agent, pool, minutes, used, resets, now.addSecs(-secondsAgo)};
        };
        const QList<je::AgentQuota> quotas = je::currentQuotas({limit("A", kSevenDays, 30, later, 10), limit("A", kFiveHours, 10, later, 10), limit("A", kFiveHours, 60, later, 500),
                                                                limit("B", kSevenDays, 95, later, 10), limit("B", kFiveHours, 99, now.addSecs(-5), 10),
                                                                limit("C", kFiveHours, 0, {}, 60, "x"), limit("D", kFiveHours, 0, {}, kFiveHours * 60 + 1), limit("E", 0, 50, later, 1)}, now);
        QCOMPARE(quotas.size(), 3);
        // 剩最少的在前；重置過的那個不算 / The least left comes first, not counting the one that was reset.
        QCOMPARE(quotas.at(0).agent, QString("B"));
        QCOMPARE(quotas.at(0).windows.size(), 1);
        QCOMPARE(quotas.at(1).agent, QString("A"));
        QCOMPARE(quotas.at(1).windows.at(0).usedPercent, 10.0);
        QCOMPARE(quotas.at(1).tightest().windowMinutes, kSevenDays);
        QCOMPARE(quotas.at(2).agent, QString("C"));
        QVERIFY(je::currentQuotas({}, now).isEmpty());
        QCOMPARE(limit("A", 1, 120, later, 0).left(), 0.0);
    }

    void unchangedReportsBecomeStaleBeforeReset() {
        const auto now = QDateTime::fromSecsSinceEpoch(1'797'000'000);
        const QList<je::AgentLimit> limits{{je::kClaudeCode, {}, kFiveHours, 30, now.addSecs(3600), now}};
        const auto fresh = je::currentQuotas(limits, now);
        QCOMPARE(je::currentQuotas(limits, now.addSecs(29 * 60)), fresh);
        const auto stale = je::currentQuotas(limits, now.addSecs(31 * 60));
        QCOMPARE(stale.size(), 1);
        QVERIFY(stale != fresh);
        QCOMPARE(stale.first().tightest().seen, now);
    }

    void claudeKeepsItsOwnRecord() {
        const QDateTime seen = QDateTime::fromMSecsSinceEpoch(1'797'000'000'000);
        const QList<je::AgentLimit> limits = je::claudeOwnLimits(claudeState(seen, QJsonValue::Null, seen.addDays(3)));
        QCOMPARE(limits, (QList<je::AgentLimit>{{je::kClaudeCode, {}, kSevenDays, 41.5, seen.addDays(3), seen}}));
        // 還沒開始用的五小時沒有重置時間 / Five hours that have not begun have no time of reset.
        const QList<je::AgentLimit> both = je::claudeOwnLimits(claudeState(seen, QJsonObject{{"utilization", 0}, {"resets_at", QJsonValue::Null}}, seen.addDays(3)));
        QCOMPARE(both.size(), 2);
        QVERIFY(both.first().windowMinutes == kFiveHours && !both.first().resetsAt.isValid());
        for (const char* nothing : {"", "{}", "[1]", R"({"cachedUsageUtilization":null})", R"({"cachedUsageUtilization":{"utilization":{"seven_day":{"utilization":null}}}})"}) {
            QVERIFY(je::claudeOwnLimits(nothing).isEmpty());
        }
    }

    void antigravityAnswersInGroups() {
        const QDateTime now = QDateTime::fromSecsSinceEpoch(1'797'000'000);
        const QList<je::AgentLimit> limits = je::antigravityLimits("starting…\n" + antigravityAnswer(now.addDays(2)) + "\n", now);
        QCOMPARE(limits.size(), 2);
        QCOMPARE(limits.at(0), (je::AgentLimit{je::kAntigravity, "Gemini models", kSevenDays, 75, now.addDays(2), now}));
        QCOMPARE(limits.at(1).left(), 100.0);
        QVERIFY(!limits.at(1).resetsAt.isValid());
        QVERIFY(je::antigravityLimits(R"({"status":"ERROR","error":"signed out"})", now).isEmpty());
        QVERIFY(je::antigravityLimits(R"({"command":{"name":"help","data":{"groups":[]}}})", now).isEmpty());
    }

    void everythingIsReadFromTheAgentsFiles() {
        QTemporaryDir home;
        QTemporaryDir config;
        const QDateTime now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        QProcessEnvironment environment;
        je::AgentLimitReader reader(je::UsageFolders::of(environment, home.path()), config.path());
        QVERIFY(reader.read().isEmpty() && !reader.usesClaude());
        write(home.filePath(".claude.json"), claudeState(now.addSecs(-600), QJsonValue::Null, now.addDays(3)));
        QVERIFY(QDir(home.path()).mkpath(".claude/projects"));
        const QString log = home.filePath(".codex/sessions/2026/12/25/rollout-a.jsonl");
        // 只讀尾端，最後一個有額度的才算；有名字的是個別模型的 / Only the end is read and the last entry with a limit counts. A named one belongs to one model.
        write(log, QByteArray(2 * 1024 * 1024, 'x') + '\n' + codexLine(now.addSecs(-60), 20, now.addDays(1)) + codexLine(now.addSecs(-30), 64, now.addDays(1)) + codexLine(now, 99, now.addDays(1), "other") + "{\"rate_limits\" half a li");
        QVERIFY(reader.usesClaude());
        QList<je::AgentQuota> quotas = je::currentQuotas(reader.read(), now);
        QCOMPARE(quotas.size(), 2);
        QCOMPARE(quotas.at(0).agent, QString(je::kCodex));
        QCOMPARE(quotas.at(0).tightest().left(), 36.0);
        QCOMPARE(quotas.at(1).tightest().left(), 58.5);
        // 狀態列回報的比較新，就以它為準 / What the status line reports is newer, so it counts.
        QVERIFY(je::recordClaudeLimits(config.filePath(je::kClaudeLimitsFile), QStringLiteral(R"({"rate_limits":{"seven_day":{"used_percentage":90,"resets_at":%1}}})").arg(now.addDays(3).toSecsSinceEpoch()).toUtf8()));
        quotas = je::currentQuotas(reader.read(), now);
        QCOMPARE(quotas.at(0).agent, QString(je::kClaudeCode));
        QCOMPARE(quotas.at(0).tightest().left(), 10.0);
        // 換了設定資料夾，狀態檔也在那裡 / With another settings folder the state file is in there as well.
        environment.insert("CLAUDE_CONFIG_DIR", home.filePath("elsewhere"));
        QCOMPARE(je::UsageFolders::of(environment, home.path()).claudeState, home.filePath("elsewhere/.claude.json"));
        QCOMPARE(je::UsageFolders::of({}, home.path()).claudeState, home.filePath(".claude.json"));
    }

    // 幾天前開始、現在還在用的對話，檔案的時間是舊的；剛開始的可能還沒有回報
    // A conversation that began days ago and is still used has an old file time, and one that has just begun may have no report yet.
    void theNewestReportMayBeInAnOldLog() {
        QTemporaryDir home;
        QTemporaryDir config;
        const QDateTime now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const auto log = [&home](const QString& name, const QByteArray& content, const QDateTime& modified) {
            const QString path = home.filePath(".codex/sessions/2026/12/25/rollout-" + name + ".jsonl");
            write(path, content);
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(modified, QFileDevice::FileModificationTime));
        };
        log("old", codexLine(now.addDays(-4), 10, now.addDays(1)) + codexLine(now.addSecs(-30), 95, now.addDays(1)), now.addDays(-4));
        for (int i = 0; i < 4; ++i) {
            log(QString::number(i), codexLine(now.addSecs(-3600), 80 + i, now.addDays(1)), now.addSecs(-3600));
            log("empty" + QString::number(i), json({{"timestamp", now.toUTC().toString(Qt::ISODateWithMs)}, {"type", "session_meta"}}) + '\n', now);
        }
        je::AgentLimitReader reader(je::UsageFolders::of({}, home.path()), config.path());
        const QList<je::AgentQuota> quotas = je::currentQuotas(reader.read(), now);
        QCOMPARE(quotas.size(), 1);
        QCOMPARE(quotas.first().tightest().usedPercent, 95.0);
    }

    void onlyTheStatusLineOfTheSettingsChanges() {
        const QString helper = "C:/je/JEditorMcp.exe";
        const auto connected = [&helper](const QByteArray& settings) { return je::connectClaudeLimits(settings, helper).value_or("refused"); };
        // 使用者的順序、縮排與其他地方的同名字都不動 / The user's order and indentation stay, and so does the same word elsewhere.
        const QByteArray own = "{\r\n  \"zebra\": \"statusLine\",\r\n  \"env\": {\"statusLine\": {\"command\": \"no\"}},\r\n"
                               "  \"statusLine\": {\"padding\": 2, \"type\": \"command\", \"command\" : \"pwsh -File C:\\\\me\\\\line.ps1 \\\"a, b}\\\"\" },\r\n  \"apple\": [1, {\"x\": 2}]\r\n}\r\n";
        QByteArray expected = own;
        expected.replace("\"pwsh -File", "\"C:/je/JEditorMcp.exe --claude-limits --pass-on | pwsh -File");
#ifdef Q_OS_WIN
        expected.replace("C:\\\\me\\\\line.ps1", "C:/me/line.ps1");
#endif
        QVERIFY(!je::passesClaudeLimits(own));
        QCOMPARE(connected(own), expected);
        QVERIFY(je::passesClaudeLimits(expected));
        QCOMPARE(connected(expected), expected);
        const QJsonObject line = QJsonDocument::fromJson(expected).object().value("statusLine").toObject();
#ifdef Q_OS_WIN
        const QString command = helper + " --claude-limits --pass-on | pwsh -File C:/me/line.ps1 \"a, b}\"";
#else
        const QString command = helper + " --claude-limits --pass-on | pwsh -File C:\\me\\line.ps1 \"a, b}\"";
#endif
        QCOMPARE(line.value("command").toString(), command);
        // 沒有狀態列、沒有檔案，或寫著空的 / Without a status line, without a file, or with an empty one.
        for (const QByteArray& settings : QList<QByteArray>{"{\"model\": \"opus\"}", "", "{}", "{\"statusLine\": null, \"model\": \"opus\"}", "{\"statusLine\": {}}"}) {
            const QJsonObject before = QJsonDocument::fromJson(settings).object();
            QJsonObject after = QJsonDocument::fromJson(connected(settings)).object();
            QCOMPARE(after.value("statusLine").toObject(), je::claudeStatusLine(helper, {}));
            after.remove("statusLine");
            QCOMPARE(after.value("model"), before.value("model"));
        }
        for (const char* broken : {"{\"statusLine\": ", "[]", "// comment\n{}"}) {
            QVERIFY(!je::connectClaudeLimits(broken, helper));
        }
        QCOMPARE(je::UsageFolders::of({}, "C:/home").claudeSettings, QString("C:/home/.claude/settings.json"));
    }

    void aStatusLineOfAnotherCopyIsConnectedAgain() {
        QTemporaryDir folder;
        const auto settings = [](const QString& helper) {
            const QString command = helper + " --claude-limits --pass-on | pwsh -File C:/me/line.ps1";
            return QJsonDocument(QJsonObject{{"model", "opus"}, {"statusLine", QJsonObject{{"command", command}, {"type", "command"}}}}).toJson();
        };
        const QString spaced = folder.filePath("an editor/JEditorMcp.exe");
        const QString plain = "C:/je/JEditorMcp.exe";
        for (const QString& quoted : {u'"' + spaced + u'"', u'\'' + spaced + u'\''}) {
            QCOMPARE(je::claudeLimitsHelper(settings(quoted)), spaced);
            QCOMPARE(je::connectClaudeLimits(settings(quoted), plain).value_or("refused"), settings(plain));
        }
        QCOMPARE(je::claudeLimitsHelper(settings(plain)), plain);
        QCOMPARE(je::connectClaudeLimits(settings(plain), spaced).value_or("refused"), settings(u'"' + spaced + u'"'));

        // 編輯器搬走或刪掉後就收不到了 / Nothing arrives any more once the editor was moved or deleted.
        const QByteArray connected = settings(u'"' + spaced + u'"');
        QVERIFY(je::passesClaudeLimits(connected) && !je::receivesClaudeLimits(connected));
        QVERIFY(QDir().mkpath(QFileInfo(spaced).path()));
        QFile helper(spaced);
        QVERIFY(helper.open(QIODevice::WriteOnly));
        helper.close();
        QVERIFY(je::receivesClaudeLimits(connected));
        // 看不出在哪裡的不猜 / One whose place cannot be told is not guessed at.
        QVERIFY(je::receivesClaudeLimits(settings("~/je/JEditorMcp.exe")));
        QVERIFY(!je::receivesClaudeLimits("{}"));
        QVERIFY(je::claudeLimitsHelper("{}").isEmpty());
    }

    void theUsersCommandWorksInGitBashToo() {
#ifndef Q_OS_WIN
        QSKIP("only Windows paths need it");
#else
        const auto behind = [](const QString& command) {
            return je::claudeStatusLine("C:/je/JEditorMcp.exe", {{"type", "command"}, {"command", command}}).value("command").toString().section(" | ", 1);
        };
        const QString pwsh = "pwsh -NoProfile -File C:\\Users\\me\\.claude\\line.ps1";
        QCOMPARE(behind(pwsh), QString("pwsh -NoProfile -File C:/Users/me/.claude/line.ps1"));
        QCOMPARE(behind("C:\\\\a\\\\b.exe ~\\x.json"), QString("C:/a/b.exe ~/x.json"));
        // 引號裡的本來就通；其他的反斜線有別的意思；cmd 要反斜線 / Inside quotes they work already, others mean something else, and cmd needs them.
        for (const QString& same : {QString("pwsh -File \"C:\\My Files\\line.ps1\""), QString("sed 's/\\s//'"), QString("jq -r .model\\.id"), QString("cmd /c C:\\me\\line.bat"), QString("~/.claude/line.sh")}) {
            QCOMPARE(behind(same), same);
        }
#endif
    }

    void claudeCanConfirmTheSameQuotaAfterItWentStale() {
        QTemporaryDir config;
        const auto path = config.filePath(je::kClaudeLimitsFile);
        const auto now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const auto reset = now.addSecs(3600);
        const auto old = now.addSecs(-3600);
        QVERIFY(je::saveLimits(path, {{je::kClaudeCode, {}, kFiveHours, 25, reset, old}}));
        const QByteArray report = QStringLiteral(R"({"rate_limits":{"five_hour":{"used_percentage":25,"resets_at":%1}}})")
                                      .arg(reset.toSecsSinceEpoch()).toUtf8();
        QVERIFY(je::recordClaudeLimits(path, report));
        const auto confirmed = je::readLimits(path);
        QCOMPARE(confirmed.size(), 1);
        QVERIFY(confirmed.first().seen >= now);
        QVERIFY(je::recordClaudeLimits(path, R"({"rate_limits":{"five_hour":{"used_percentage":null}}})"));
        QCOMPARE(je::readLimits(path), confirmed);
    }

    void retryAnIncompleteClaudeReportWithUnchangedMetadata() {
        QTemporaryDir home;
        QTemporaryDir config;
        je::AgentLimitReader reader(je::UsageFolders::of({}, home.path()), config.path());
        const QString path = home.filePath(".claude.json");
        const auto now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const QByteArray valid = claudeState(now, QJsonValue::Null, now.addDays(3));
        const auto replace = [&](const QByteArray& content) {
            write(path, content);
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(now, QFileDevice::FileModificationTime));
        };
        replace(QByteArray(valid.size(), ' '));
        QVERIFY(reader.read().isEmpty());
        replace(valid);
        QCOMPARE(reader.read().size(), 1);
    }

    void antigravityIsAskedOnlyWithConsent() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty()) {
            QSKIP("no Python for the stand-in");
        }
        QTemporaryDir dir;
        const auto standIn = [&dir](const QByteArray& version, const QByteArray& answer) {
            write(dir.filePath("answer.json"), answer);
            write(dir.filePath("agy.py"), "import os, subprocess, sys\nhere = os.path.dirname(os.path.abspath(__file__))\n"
                                          "open(os.path.join(here, 'calls.txt'), 'a').write(' '.join(sys.argv[1:]) + '\\n')\n"
                                          "if sys.argv[1] == '--version':\n    print('" + version + "')\n    sys.exit()\n"
                                          "assert os.environ['AGY_CLI_DISABLE_AUTO_UPDATE'] == 'true'\n"
                                          // 有的版本會留下它啟動的程式 / Some versions leave programs behind that they started.
                                          "left = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], stdout=subprocess.DEVNULL)\n"
                                          "open(os.path.join(here, 'left.txt'), 'w').write(str(left.pid))\n"
                                          "print(open(os.path.join(here, 'answer.json')).read())\n");
        };
        const auto calls = [&dir] {
            QFile file(dir.filePath("calls.txt"));
            return file.open(QIODevice::ReadOnly) ? file.readAll().replace("\r", "") : QByteArray();
        };
        const auto left = [](const je::AgentLimitWatch& watch) {
            const auto quotas = watch.quotas();
            const auto found = std::find_if(quotas.cbegin(), quotas.cend(), [](const je::AgentQuota& each) { return each.agent == QLatin1StringView(je::kAntigravity); });
            return found == quotas.cend() ? -1.0 : found->tightest().left();
        };
        standIn("agy 1.6.4", antigravityAnswer(QDateTime::currentDateTimeUtc().addDays(2)));
        je::AgentLimitWatch watch(je::configDirectory());
        watch.setAntigravity({python, dir.filePath("agy.py")});
        QTest::qWait(500);
        QVERIFY(watch.hasAntigravity() && !watch.asksAntigravity());
        QCOMPARE(calls(), QByteArray());
        watch.setAsksAntigravity(true);
        QTRY_COMPARE_WITH_TIMEOUT(left(watch), 25.0, kTimeoutMs);
        QCOMPARE(calls(), QByteArray("--version\nusage --output-format json\n"));
        QFile pid(dir.filePath("left.txt"));
        QVERIFY(pid.open(QIODevice::ReadOnly));
        const qint64 leftover = pid.readAll().toLongLong();
        QTRY_VERIFY_WITH_TIMEOUT(!je::processRuns(leftover), kTimeoutMs);
        // 剛問過就不再問，別的視窗也一樣 / Asked just now means not again, for another window as well.
        je::AgentLimitWatch other(je::configDirectory());
        other.setAntigravity({python, dir.filePath("agy.py")});
        watch.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(left(other), 25.0, kTimeoutMs);
        QTest::qWait(300);
        QCOMPARE(calls().count("usage"), 1);
        // 不要問了，數字也跟著消失 / Told to stop, the numbers go as well.
        watch.setAsksAntigravity(false);
        QTRY_COMPARE_WITH_TIMEOUT(left(watch), -1.0, kTimeoutMs);
        // 太舊的版本會把 usage 當成要問模型的話，所以不執行 / A version that is too old takes "usage" for a prompt, so it is not run.
        standIn("agy 1.5.21", "{}");
        watch.setAntigravity({python, dir.filePath("agy.py")});
        watch.setAsksAntigravity(true);
        QTRY_VERIFY_WITH_TIMEOUT(watch.antigravityProblem().contains("1.5.22"), kTimeoutMs);
        QCOMPARE(calls().count("usage"), 1);
        // 沒登入時說原因 / It says why when nobody is signed in.
        watch.setAsksAntigravity(false);
        standIn("agy 1.6.4", R"({"status":"ERROR","error":"signed out"})");
        watch.setAntigravity({python, dir.filePath("agy.py")});
        watch.setAsksAntigravity(true);
        QTRY_VERIFY_WITH_TIMEOUT(watch.antigravityProblem().contains("signed in"), kTimeoutMs);
    }
};

QTEST_MAIN(TestAgentLimits)
#include "test_agent_limits.moc"
