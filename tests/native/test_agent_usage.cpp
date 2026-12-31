// 代理的用量：價格、去掉重複的紀錄、接著讀、訂閱額度，以及真的輔助程式。
// What agents used: prices, repeated records, reading on from where it stopped, the subscription's limits, and the real helper.

#include "core/AgentLimits.h"
#include "core/AgentUsage.h"
#include "core/LogState.h"
#include "core/ModelPrices.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

namespace {

constexpr int kProcessMs = 20000;
const std::atomic_bool kGoOn = false;

QByteArray line(const QJsonObject& json) {
    return QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n';
}

QByteArray claudeReply(const QString& id, int output, const QString& time = QStringLiteral("2026-12-20T10:00:00.000Z"), const QString& model = QStringLiteral("claude-opus-5-6")) {
    const QJsonObject usage{{"input_tokens", 10}, {"output_tokens", output}, {"cache_read_input_tokens", 1000}, {"cache_creation_input_tokens", 300},
                            {"cache_creation", QJsonObject{{"ephemeral_1h_input_tokens", 100}, {"ephemeral_5m_input_tokens", 200}}}};
    return line({{"type", "assistant"}, {"timestamp", time}, {"cwd", "C:/work/shop"}, {"requestId", "r" + id},
                 {"message", QJsonObject{{"id", id}, {"model", model}, {"usage", usage}, {"content", "secret text"}}}});
}

QByteArray codexCount(qint64 total, qint64 input, qint64 cached, qint64 output, double used = 12, qint64 resets = 4102444800) {
    // 欄位順序照真的檔案：種類在最前面 / The fields in the order of the real files, which put the kind first.
    return QStringLiteral(R"j({"timestamp":"2026-12-21T10:00:00.000Z","ordinal":7,"type":"event_msg","payload":{"type":"token_count",)j"
                          R"j("info":{"total_token_usage":{"total_tokens":%1},"last_token_usage":{"input_tokens":%2,"cached_input_tokens":%3,"output_tokens":%4}},)j"
                          R"j("rate_limits":{"limit_id":"codex","limit_name":null,"primary":{"used_percent":%5,"window_minutes":10080,"resets_at":%6},"secondary":null}}})j")
               .arg(total).arg(input).arg(cached).arg(output).arg(used).arg(resets).toUtf8() + '\n';
}

QByteArray codexContext(const QString& model) {
    return line({{"timestamp", "2026-12-21T09:00:00.000Z"}, {"type", "turn_context"}, {"payload", QJsonObject{{"model", model}, {"cwd", "C:/work/shop/api"}}}});
}

void write(const QString& path, const QByteArray& content, QIODevice::OpenMode mode = QIODevice::WriteOnly) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(mode));
    QCOMPARE(file.write(content), content.size());
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-9;
}

struct Home {
    QTemporaryDir dir;
    je::UsageFolders folders = je::UsageFolders::of(QProcessEnvironment(), dir.path());
    QString claude(const QString& name) const { return dir.filePath(".claude/projects/C--work-shop/" + name); }
    QString codex(const QString& name) const { return dir.filePath(".codex/sessions/2026/12/21/" + name); }
    bool update(je::UsageLedger& ledger, const QDateTime& since = {}, const QSet<QString>& conversations = {}) const {
        return ledger.update(je::findUsageSources(folders), since, conversations, kGoOn, [](const je::UsageReport&) {});
    }
};

je::UsageTotal sum(const je::UsageLedger& ledger) {
    je::UsageTotal total;
    for (const je::UsageRow& row : ledger.report().rows) {
        total += row.total;
    }
    return total;
}

}  // namespace

class TestAgentUsage : public QObject {
    Q_OBJECT

private slots:
    void pricesFollowTheRequest() {
        const auto million = [](qint64 je::RequestTokens::*kind) {
            je::RequestTokens tokens;
            tokens.*kind = 1'000'000;
            return tokens;
        };
        QVERIFY(near(*je::costOf("claude-opus-5-6", million(&je::RequestTokens::input)), 4));
        QVERIFY(near(*je::costOf("claude-opus-5-6", million(&je::RequestTokens::cacheWrite)), 5));
        QVERIFY(near(*je::costOf("claude-opus-5-6", million(&je::RequestTokens::longCacheWrite)), 8));
        QVERIFY(near(*je::costOf("claude-opus-5-6", million(&je::RequestTokens::cacheRead)), 0.20));
        QVERIFY(near(*je::costOf("claude-opus-5-6", million(&je::RequestTokens::output)), 20));
        QVERIFY(near(*je::costOf("claude-haiku-4-5-20251001", million(&je::RequestTokens::output)), 5));
        QVERIFY(near(*je::costOf("claude-opus-5-6[1m]", million(&je::RequestTokens::output)), 20));
        // 提示長的時候整個請求都比較貴 / A long prompt makes the whole request cost more.
        QVERIFY(near(*je::costOf("claude-haiku-5-5", {.input = 100'000, .output = 1000}), 0.0105));
        QVERIFY(near(*je::costOf("claude-haiku-5-5", {.input = 100'001, .output = 0}), 0.0500005));
        QVERIFY(near(*je::costOf("gpt-6.3-astra", {.input = 300'000, .output = 1000}), 4.86));
        je::RequestTokens fast{.output = 1'000'000};
        fast.fast = true;
        QVERIFY(near(*je::costOf("claude-opus-5-5", fast), 40));
        QVERIFY(near(*je::costOf("claude-opus-5-5", {.searches = 3}), 0.03));
        // 其他廠商的，以及轉售商與代理自己的寫法 / Other vendors, and the spellings of resellers and agents.
        QVERIFY(near(*je::costOf("gemini-3.8-flash", million(&je::RequestTokens::output)), 7.5));
        QVERIFY(near(*je::costOf("gemini-3.1-pro-preview", {.input = 200'001}), 0.800004));
        for (const char* name : {"claude-sonnet-4.5", "anthropic/claude-sonnet-4.5", "us.anthropic.claude-sonnet-4-5-20250929-v1:0", "claude-sonnet-4-5@20250929"}) {
            QVERIFY2(je::costOf(name, million(&je::RequestTokens::output)) == 15.0, name);
        }
        QVERIFY(near(*je::costOf("MiniMaxAI/MiniMax-M4", million(&je::RequestTokens::input)), 0.8));
        // 名稱相近的不算 / A similar name is not the same model.
        QVERIFY(!je::costOf("gpt-5.4-micro", fast));
        QVERIFY(!je::costOf("claude-opus-9", fast));
    }

    void aReplyWrittenAsSeveralLinesCountsOnce() {
        je::UsageLog log(je::kClaudeCode);
        for (const QByteArray& each : {claudeReply("a", 5), claudeReply("b", 7), claudeReply("a", 50), claudeReply("a", 50)}) {
            log.addLine(each);
        }
        log.addLine(claudeReply("c", 9, "2026-12-20T10:00:00.000Z", "<synthetic>"));
        log.addLine("{\"type\":\"user\",\"text\":\"\\\"usage\\\" \\\"assistant\\\"\"}");
        log.addLine("{\"usage\" \"assistant\" broken");
        const QList<je::UsageRow> rows = log.rows();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().folder, QString("C:/work/shop"));
        QCOMPARE(rows.first().model, QString("claude-opus-5-6"));
        QCOMPARE(rows.first().total.output, 57);
        QCOMPARE(rows.first().total.input, 20);
        QCOMPARE(rows.first().total.cacheWrite, 600);
        QCOMPARE(rows.first().total.cacheRead, 2000);
        QVERIFY(near(rows.first().total.cost, (20 * 4 + 400 * 5 + 200 * 8 + 2000 * 0.2 + 57 * 20) / 1e6));
    }

    void codexCountsTheSameTotalOnce() {
        je::UsageLog log(je::kCodex);
        for (const QByteArray& each : {codexContext("gpt-6.3-astra"), codexCount(1100, 1000, 800, 100), codexCount(1100, 1000, 800, 100), codexContext("mystery"),
                                       codexCount(1310, 200, 0, 10, 34)}) {
            log.addLine(each);
        }
        const QList<je::UsageRow> rows = log.rows();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).model, QString("gpt-6.3-astra"));
        QCOMPARE(rows.at(0).total.input, 200);
        QCOMPARE(rows.at(0).total.cacheRead, 800);
        QCOMPARE(rows.at(0).total.tokens(), 1100);
        QVERIFY(near(rows.at(0).total.cost, (200 * 8 + 800 * 0.4 + 100 * 40) / 1e6));
        // 不認得的模型有 token、沒有花費 / An unknown model has tokens but no cost.
        QCOMPARE(rows.at(1).total.unpriced, 210);
        QCOMPARE(rows.at(1).total.cost, 0.0);
    }

    void onlyNewLinesAreRead() {
        Home home;
        const QString path = home.claude("s1.jsonl");
        write(path, claudeReply("a", 5) + claudeReply("b", 7).chopped(20));
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QCOMPARE(sum(ledger).output, 5);
        QVERIFY(!home.update(ledger));
        // 存檔再讀回來，接著讀完剩下的半行，以及同一則回覆的下一行
        // Saved and loaded, it finishes the half line and goes on with another line of the same reply.
        const QString saved = home.dir.filePath("usage.json");
        QVERIFY(ledger.save(saved));
        write(path, claudeReply("a", 5) + claudeReply("b", 7) + claudeReply("b", 70), QIODevice::WriteOnly);
        je::UsageLedger again = je::UsageLedger::load(saved);
        QCOMPARE(sum(again).output, 5);
        QVERIFY(home.update(again));
        QCOMPARE(sum(again).output, 75);
        QFile file(saved);
        QVERIFY(again.save(saved) && file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("secret"));
        // 變短的檔案從頭讀；刪掉的檔案數字還在 / A shorter file is read again, and a deleted one keeps its numbers.
        write(path, claudeReply("z", 1));
        QVERIFY(home.update(again));
        QCOMPARE(sum(again).output, 1);
        QVERIFY(QFile::remove(path));
        QVERIFY(!home.update(again));
        QCOMPARE(sum(again).output, 1);
    }

    void rewrittenClaudeLogReplacesOnlyItsOwnSavedTotal() {
        Home home;
        const QString path = home.claude("s1.jsonl");
        const QString old = home.claude("s2.jsonl");
        write(path, claudeReply("a", 5));
        write(old, claudeReply("b", 4));
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        const QString saved = home.dir.filePath("usage.json");
        QVERIFY(ledger.save(saved));
        QVERIFY(QFile::remove(old));
        const QDateTime later = QFileInfo(path).lastModified().addSecs(5);
        write(path, claudeReply("a", 8));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(later, QFileDevice::FileModificationTime));
        file.close();
        ledger = je::UsageLedger::load(saved);
        QVERIFY(home.update(ledger));
        QCOMPARE(sum(ledger).output, 12);
        QVERIFY(!home.update(ledger));

        QVERIFY(ledger.save(saved));
        ledger = je::UsageLedger::load(saved);
        const auto sources = je::findUsageSources(home.folders);
        write(path, claudeReply("a", 6));
        const auto rescan = [&](const QDateTime& since, const QSet<QString>& conversations) {
            return ledger.update(sources, since, conversations, kGoOn, [](const je::UsageReport&) {}, je::UsageScan::RescanClaude);
        };
        const QDateTime tomorrow = later.addDays(1);
        QVERIFY(!rescan(tomorrow, {}));
        QCOMPARE(sum(ledger).output, 12);
        QVERIFY(rescan(tomorrow, {"s1"}));
        QCOMPARE(sum(ledger).output, 10);
        QVERIFY(QFile::remove(path));
        QVERIFY(!rescan({}, {}));
        QCOMPARE(sum(ledger).output, 10);
    }

    void claudeRepliesWithoutIdsCountIndividually() {
        je::UsageLog log(je::kClaudeCode);
        for (const int output : {5, 7}) {
            QByteArray reply = claudeReply("a", output);
            reply.replace("\"id\":\"a\",", "");
            reply.replace("\"requestId\":\"ra\",", "");
            reply.replace("\"type\":\"assistant\"", "\"type\" : \"assistant\"");
            log.addLine(reply);
        }
        const auto rows = log.rows();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().total.output, 12);
    }

    void legacyLedgerReplaysOnlyForDifferentPrices() {
        Home home;
        const QString path = home.codex("rollout-1.jsonl");
        write(path, codexContext("gpt-5.4") + codexCount(1000, 0, 0, 1000));
        const auto source = je::findUsageSources(home.folders).first();
        je::UsageLog log(je::kCodex);
        QVERIFY(log.read(source, kGoOn, [](qint64) {}));
        QJsonObject legacy = log.save();
        legacy.remove("rates");
        const QString key = source.agent + '|' + source.key;
        const QString saved = home.dir.filePath("usage.json");
        for (const QDate date : {je::pricesAsOf(), je::pricesAsOf().addDays(-1), QDate()}) {
            write(saved, line({{"version", 2}, {"prices", date.toString(Qt::ISODate)}, {"logs", QJsonObject{{key, legacy}}}}));
            auto ledger = je::UsageLedger::load(saved);
            QCOMPARE(sum(ledger).output, 1000);
            QCOMPARE(home.update(ledger), date != je::pricesAsOf());
            QCOMPARE(sum(ledger).output, 1000);
        }
    }

    void interruptedReadKeepsThePriorTotal() {
        Home home;
        const QString path = home.claude("s1.jsonl");
        write(path, claudeReply("a", 10));
        je::UsageLog log(je::kClaudeCode);
        QVERIFY(log.read(je::findUsageSources(home.folders).first(), kGoOn, [](qint64) {}));
        write(path, claudeReply("b", 15), QIODevice::Append);
        std::atomic_bool cancelled = false;
        const auto source = je::findUsageSources(home.folders).first();
        QVERIFY(!log.read(source, cancelled, [&](qint64) { cancelled = true; }));
        QCOMPARE(log.rows().first().total.output, 10);
        QVERIFY(log.read(source, kGoOn, [](qint64) {}));
        QCOMPARE(log.rows().first().total.output, 25);
    }

    void newRatesRepriceAvailableLogsOnly() {
        Home home;
        const QString path = home.codex("rollout-1.jsonl");
        const QString old = home.codex("rollout-2.jsonl");
        const QByteArray log = codexContext("gpt-5.4") + codexCount(1000, 0, 0, 1000);
        write(path, log);
        write(old, log);
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QVERIFY(near(sum(ledger).cost, 0.030));
        const QString saved = home.dir.filePath("usage.json");
        QVERIFY(ledger.save(saved));
        QVERIFY(QFile::remove(old));

        const auto prices = je::ModelPrices::fromModelsDev(R"j({
            "openai":{"models":{"gpt-5.4":{"cost":{"input":2,"output":30,"cache_read":0.2}}}},
            "google":{"models":{"gemini-2.5-pro":{"cost":{"input":2,"output":8,"cache_read":0.2}}}},
            "anthropic":{"models":{"claude-opus-5-6":{"cost":{"input":4,"output":20,"cache_read":0.2,"cache_write":5}}}}
        })j");
        QVERIFY(prices);
        ledger = je::UsageLedger::load(saved);
        ledger.setPrices(*prices);
        QVERIFY(!home.update(ledger, QDateTime::currentDateTimeUtc().addDays(1)));
        const std::atomic_bool cancelled = true;
        QVERIFY(!ledger.update(je::findUsageSources(home.folders), {}, {}, cancelled, [](const je::UsageReport&) {}));
        QVERIFY(near(sum(ledger).cost, 0.030));
        QVERIFY(home.update(ledger));
        QCOMPARE(sum(ledger).output, 2000);
        QVERIFY(near(sum(ledger).cost, 0.045));
        QVERIFY(je::conversationTotals(ledger.report().rows).isEmpty());
        QVERIFY(ledger.save(saved));
        ledger = je::UsageLedger::load(saved);
        ledger.setPrices(*prices);
        QVERIFY(!home.update(ledger));
        QVERIFY(near(sum(ledger).cost, 0.045));
        write(old, log);
        QVERIFY(home.update(ledger));
        QVERIFY(near(sum(ledger).cost, 0.060));
    }

    void hugeLinesAndArchivedSessions() {
        Home home;
        const QByteArray image = line({{"type", "user"}, {"image", QString(18 * 1024 * 1024, u'x')}});
        write(home.claude("s1/subagents/agent-1.jsonl"), image + claudeReply("a", 5));
        write(home.codex("rollout-1.jsonl"), codexContext("gpt-6.3-astra") + codexCount(1100, 1000, 800, 100));
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QCOMPARE(sum(ledger).output, 105);
        QVERIFY(QDir().mkpath(home.dir.filePath(".codex/archived_sessions")));
        QVERIFY(QFile::rename(home.codex("rollout-1.jsonl"), home.dir.filePath(".codex/archived_sessions/rollout-1.jsonl")));
        home.update(ledger);
        QCOMPARE(sum(ledger).output, 105);
        // 太舊的不讀 / Logs that are too old are left alone.
        je::UsageLedger recent;
        QVERIFY(!home.update(recent, QDateTime::currentDateTimeUtc().addDays(1)));
    }

    /// Codex 整段對話都開著紀錄檔，修改時間停在開始的時候 / Codex keeps a log open for the whole conversation, and its modification time stays at the beginning.
    void aLogThatStaysOpenIsFollowed() {
        Home home;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QDateTime begun = now.addDays(-3);
        const QString path = home.codex("rollout-2026-12-21T18-45-37-c9.jsonl");
        const auto at = [](QByteArray entry, const QDateTime& time) { return entry.replace("2026-12-21T10:00:00.000Z", time.toString(Qt::ISODateWithMs).toLatin1()); };
        write(path, codexContext("gpt-5.6-sol") + at(codexCount(1100, 1000, 800, 100), begun));
        QFile log(path);
        QVERIFY(log.open(QIODevice::Append | QIODevice::Unbuffered));
        const auto add = [&](const QByteArray& entry) {
            QCOMPARE(log.write(entry), entry.size());
            QVERIFY(log.setFileTime(begun, QFileDevice::FileModificationTime));
        };
        add({});
        const QDateTime today = now.addSecs(-3600);
        je::UsageLedger ledger;
        QVERIFY(!home.update(ledger, today));
        add(at(codexCount(2200, 1000, 800, 30), now.addSecs(-60)));
        QVERIFY(home.update(ledger, today));
        QCOMPARE(sum(ledger).output, 130);
        QVERIFY(!home.update(ledger, today));
        // 最後一筆可能帶著很長的輸出 / The last entry may carry a long output.
        add(at(codexCount(3300, 1000, 800, 7), now));
        add("{\"timestamp\":\"" + now.toString(Qt::ISODateWithMs).toLatin1() + "\",\"type\":\"response_item\",\"payload\":\"" + QByteArray(100'000, 'x') + "\"}\n");
        QVERIFY(home.update(ledger, today));
        QCOMPARE(sum(ledger).output, 137);
        const QList<je::UsageSource> sources = je::findUsageSources(home.folders, je::kCodex);
        QCOMPARE(sources.size(), 1);
        QCOMPARE(sources.first().modified, now.toMSecsSinceEpoch());
        QCOMPARE(sources.first().size, log.size());
    }

    void theLastEntryTellsTheTime() {
        const qint64 ten = QDateTime::fromString("2026-12-21T10:00:00.000Z", Qt::ISODateWithMs).toMSecsSinceEpoch();
        QCOMPARE(je::lastEntryTime(codexContext("a") + codexCount(1, 1, 0, 0)), std::optional(ten));
        // 寫到一半的那一行不算 / A line that is half written does not count.
        QCOMPARE(je::lastEntryTime(codexCount(1, 1, 0, 0) + "{\"timestamp\":\"2026-12-2"), std::optional(ten));
        QVERIFY(!je::lastEntryTime("nothing"));
        QVERIFY(!je::lastEntryTime("{\"timestamp\":\"soon\"}"));
    }

    void linesAreGroupedAndFiltered() {
        const auto row = [](int day, const char* model, const char* folder, qint64 output) {
            return je::UsageRow{{2026, 12, day}, "Claude Code", model, folder, {0, 0, 0, output, 0, 0}};
        };
        const QList<je::UsageRow> rows{row(1, "a", "C:/work/shop", 1), row(2, "b", "C:/work/shop/api", 5), row(3, "a", "C:/work/shopping", 3)};
        const auto names = [](const QList<je::UsageLine>& lines) {
            QStringList names;
            for (const je::UsageLine& each : lines) {
                names.append(each.name + u'=' + QString::number(each.total.output));
            }
            return names.join(u' ');
        };
        QCOMPARE(names(je::summarizeUsage(rows, {}, je::UsageGroup::Model)), QString("b=5 a=4"));
        QCOMPARE(names(je::summarizeUsage(rows, {{2026, 12, 2}, {}}, je::UsageGroup::Day)), QString("2026-12-03=3 2026-12-02=5"));
        QCOMPARE(names(je::summarizeUsage(rows, {}, je::UsageGroup::Agent)), QString("Claude Code=9"));
        QCOMPARE(names(je::summarizeUsage(rows, {{}, "C:/work/shop"}, je::UsageGroup::Project)), QString("C:/work/shop/api=5 C:/work/shop=1"));
    }

    void countsAreShort() {
        QLocale::setDefault(QLocale::c());
        QCOMPARE(je::shortCount(999), QString("999"));
        QCOMPARE(je::shortCount(12'340), QString("12.3 K"));
        QCOMPARE(je::shortCount(999'960), QString("1.0 M"));
        QCOMPARE(je::shortCount(17'660'555'928), QString("17.7 B"));
    }

    /// 真的輔助程式：記下額度，也把資料原樣交給下一個指令 / The real helper keeps the limits and hands the data on unchanged.
    void theStatusLineKeepsTheLimits() {
        QTemporaryDir config;
        const QByteArray input = R"({"model":{"display_name":"Opus"},"rate_limits":{"five_hour":{"used_percentage":23.5,"resets_at":4102444800},"seven_day":{"used_percentage":81,"resets_at":4102444800}}})";
        const auto run = [&](const QStringList& arguments) {
            QProcess process;
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
            environment.insert("JEDITOR_CONFIG_DIR", config.path());
            process.setProcessEnvironment(environment);
            process.start(QStringLiteral(JEDITOR_MCP_HELPER), arguments);
            process.write(input);
            process.closeWriteChannel();
            return process.waitForFinished(kProcessMs) && process.exitCode() == 0 ? process.readAllStandardOutput() : QByteArray("failed");
        };
        QCOMPARE(run({"--claude-limits", "--pass-on"}), input);
        QCOMPARE(run({"--claude-limits"}), QByteArray());
        const QList<je::AgentLimit> limits = je::readLimits(config.filePath(je::kClaudeLimitsFile));
        QCOMPARE(limits.size(), 2);
        QCOMPARE(limits.at(0).usedPercent, 23.5);
        QCOMPARE(limits.at(0).windowMinutes, 300);
        QCOMPARE(limits.at(1).usedPercent, 81.0);
        // 還沒有回答過的工作階段沒有額度，不能蓋掉舊的 / A session without an answer yet has no limits and must not erase the old ones.
        QVERIFY(je::recordClaudeLimits(config.filePath(je::kClaudeLimitsFile), "{}"));
        QCOMPARE(je::readLimits(config.filePath(je::kClaudeLimitsFile)).size(), 2);
    }

    void theStatusLineKeepsTheUsersCommand() {
        // 反斜線只有在 Windows 上才是分隔符號 / Only on Windows does a backslash separate folders.
        const QString helper = QDir::toNativeSeparators("C:/Program Files/JEditor/JEditorMcp.exe");
        QCOMPARE(je::claudeStatusLine("C:/je/JEditorMcp.exe", {}).value("command").toString(), QString("C:/je/JEditorMcp.exe --claude-limits"));
        const QJsonObject combined = je::claudeStatusLine(QDir::fromNativeSeparators(helper), {{"type", "command"}, {"command", "~/.claude/statusline.sh"}, {"padding", 2}});
        QCOMPARE(combined.value("command").toString(), QString("\"C:/Program Files/JEditor/JEditorMcp.exe\" --claude-limits --pass-on | ~/.claude/statusline.sh"));
        QCOMPARE(combined.value("padding").toInt(), 2);
        QCOMPARE(je::claudeStatusLine(helper, combined), combined);
    }

    void conversationsAreAddedUpFromTheirBeginning() {
        Home home;
        const auto meta = [](const QString& id, const QString& conversation) {
            return line({{"type", "session_meta"}, {"payload", QJsonObject{{"id", id}, {"session_id", conversation}, {"cwd", "C:/work/shop"}}}});
        };
        write(home.claude("s1.jsonl"), claudeReply("a", 100));
        write(home.claude("s1/subagents/agent-1.jsonl"), claudeReply("b", 20));
        write(home.claude("s2.jsonl"), claudeReply("c", 3));
        // 子代理的紀錄接著抄了上層的開頭 / A sub-agent's log goes on with its parent's beginning.
        write(home.codex("rollout-2026-12-21T09-00-00-c1.jsonl"), meta("c1", "c1") + codexContext("gpt-5.6-sol") + codexCount(500, 400, 0, 100));
        write(home.codex("rollout-2026-12-21T09-30-00-c2.jsonl"), meta("c2", "c1") + meta("c1", "c1") + codexContext("gpt-5.6-sol") + codexCount(50, 40, 0, 10));
        write(home.codex("rollout-2025-01-01T09-30-00-c0.jsonl"), (meta("c0", "c0") + codexContext("gpt-5.6-sol") + codexCount(9, 8, 0, 1)).replace("2026-12-21", "2025-01-01"));
        QFile old(home.codex("rollout-2025-01-01T09-30-00-c0.jsonl"));
        QVERIFY(old.open(QIODevice::ReadWrite));
        QVERIFY(old.setFileTime(QDateTime(QDate(2025, 1, 1), QTime(10, 0)), QFileDevice::FileModificationTime));
        old.close();
        je::UsageLedger ledger;
        const QDateTime tomorrow = QDateTime::currentDateTimeUtc().addDays(1);
        QVERIFY(!home.update(ledger, tomorrow));
        QVERIFY(home.update(ledger, tomorrow, {"s1", "c1"}));
        const QHash<QString, je::UsageTotal> totals = je::conversationTotals(ledger.report().rows);
        QCOMPARE(totals.size(), 2);
        QCOMPARE(totals.value("s1").output, 120);
        QCOMPARE(totals.value("c1").output, 110);
        // 存檔之後仍然知道 / Still known after saving.
        const QString file = home.dir.filePath("ledger.json");
        QVERIFY(ledger.save(file));
        QCOMPARE(je::conversationTotals(je::UsageLedger::load(file).report().rows).value("c1").output, 110);
    }
};

QTEST_GUILESS_MAIN(TestAgentUsage)
#include "test_agent_usage.moc"
