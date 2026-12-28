#include "core/ModelPrices.h"

#include <QtTest>

namespace {

const QByteArray kCatalog = R"j({
    "openai":{"models":{
        "gpt-5.4":{"cost":{"input":3,"cache_read":0.3,"output":16}},
        "gpt-5.4-2026-12-20":{"cost":{"input":99,"output":99}},
        "gpt-new":{"name":"discard this","cost":{"input":2,"output":4,"tiers":[
            {"tier":{"type":"context","size":200},"input":7,"output":8,"cache_read":1},
            {"tier":{"type":"context","size":100},"input":5,"output":6,"cache_read":0.5}]}},
        "gpt-picture":{"modalities":{"input":["text"],"output":["image"]},"cost":{"input":2,"output":3}},
        "gpt-partial":{"cost":{"input":1}},
        "gpt-5.2":{"cost":{"input":2,"output":4,"cache_read":-1}},
        "gpt-huge":{"cost":{"input":1e99,"output":1}},
        "gpt-bad":{"cost":{"input":1,"output":"5"}},
        "gpt-tier":{"cost":{"input":1,"output":5,"tiers":[{"tier":{"type":"context","size":100},"input":1}]}},
        "claude-fake":{"cost":{"input":1,"output":2}}
    }},
    "anthropic":{"models":{"claude-future":{"cost":{"input":2,"output":8,"cache_read":0.1,"cache_write":3}}}},
    "google":{"models":{"gemini-next":{"cost":{"input":3,"output":10}}}},
    "reseller":{"models":{"gpt-wrong":{"cost":{"input":1,"output":2}}}}
})j";

}  // namespace

class TestModelPrices : public QObject {
    Q_OBJECT

private slots:
    void usesValidatedDirectPrices() {
        const auto prices = je::ModelPrices::fromModelsDev(kCatalog);
        QVERIFY(prices);
        QCOMPARE(prices->costOf("openai/gpt-5.4-2026-12-20", {.output = 1'000'000}).value(), 16.0);
        QCOMPARE(prices->costOf("gpt-5.4", {.input = 1'000'000}).value(), 6.0);
        QCOMPARE(prices->costOf("claude-future", {.cacheWrite = 1'000'000}).value(), 3.0);
        QCOMPARE(prices->costOf("claude-future", {.longCacheWrite = 1'000'000}).value(), 4.0);
        QCOMPARE(prices->costOf("gemini-next", {.cacheRead = 1'000'000}).value(), 3.0);
        QCOMPARE(prices->costOf("gpt-5.2", {.output = 1'000'000}).value(), 14.0);
        for (const char* id : {"gpt-bad", "gpt-partial", "gpt-huge", "gpt-tier", "gpt-picture", "gpt-wrong", "claude-fake", "gpt-new-mini"}) {
            QVERIFY2(!prices->costOf(id, {.input = 1}), id);
        }
    }

    void keepsContextThresholdsInCache() {
        const auto original = je::ModelPrices::fromModelsDev(kCatalog);
        QVERIFY(original);
        const QByteArray cache = original->toJson();
        QVERIFY(!cache.contains("discard this") && !cache.contains("reseller") && !cache.contains("gpt-bad"));
        const auto prices = je::ModelPrices::fromModelsDev(cache);
        QVERIFY(prices);
        QCOMPARE(prices->toJson(), cache);
        QCOMPARE(prices->costOf("gpt-new", {.input = 100}).value(), 200.0 / 1e6);
        QCOMPARE(prices->costOf("gpt-new", {.input = 100, .cacheRead = 1}).value(), 500.5 / 1e6);
        QCOMPARE(prices->costOf("gpt-new", {.input = 201, .output = 1}).value(), (201 * 7.0 + 8) / 1e6);
        QCOMPARE(prices->fingerprint("gpt-new"), original->fingerprint("gpt-new"));
        QCOMPARE(prices->fingerprint("gpt-5.2"), je::ModelPrices{}.fingerprint("gpt-5.2"));
        QVERIFY(prices->fingerprint("gpt-new") != je::ModelPrices{}.fingerprint("gpt-new"));
        const auto changed = je::ModelPrices::fromModelsDev(QByteArray(kCatalog).replace("\"size\":200", "\"size\":201"));
        QVERIFY(changed);
        QVERIFY(changed->fingerprint("gpt-new") != original->fingerprint("gpt-new"));
    }

    void rejectsIncompleteDownloads() {
        QVERIFY(!je::ModelPrices::fromModelsDev("{"));
        QVERIFY(!je::ModelPrices::fromModelsDev("{}"));
        QVERIFY(!je::ModelPrices::fromModelsDev(QByteArray(kCatalog).replace("google", "resale")));
        QVERIFY(!je::ModelPrices::fromModelsDev(QByteArray(kCatalog).replace("\"cache_write\":3", "\"cache_write\":-1")));
    }
};

QTEST_GUILESS_MAIN(TestModelPrices)
#include "test_model_prices.moc"
