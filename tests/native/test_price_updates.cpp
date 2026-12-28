#include "core/PriceUpdates.h"
#include "core/Settings.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr char kPrices[] = R"({
    "openai":{"models":{"gpt-5.4":{"cost":{"input":3,"cache_read":0.3,"output":17}}}},
    "anthropic":{"models":{"claude-sonnet-4-6":{"cost":{"input":3,"cache_read":0.3,"output":15}}}},
    "google":{"models":{"gemini-2.5-flash":{"cost":{"input":0.3,"cache_read":0.03,"output":2.5}}}}
})";

void write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestPriceUpdates : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no Python for the stand-in");
        }
        const QString script = config_.filePath("curl.py");
        write(script, R"(from pathlib import Path
import sys
root = Path(__file__).parent
with (root / 'calls').open('a') as out:
    print(' '.join(sys.argv[1:]), file=out)
sys.stdout.buffer.write((root / 'response').read_bytes())
)");
        curl_ = {python, script};
    }

    void init() {
        je::openSettings()->clear();
        QFile::remove(cache_);
        QFile::remove(calls_);
        write(response_, kPrices);
    }

    void dailyCheckAndOptOut() {
        QVERIFY(!je::priceUpdatesEnabled());
        QVERIFY(!je::updatePrices(config_.path(), curl_).updated.isValid());
        QVERIFY(!QFile::exists(calls_));
        je::openSettings()->setValue(je::kUpdatePricesKey, true);
        const auto fresh = je::updatePrices(config_.path(), curl_);
        QCOMPARE(fresh.updated, QDate::currentDate());
        QCOMPARE(fresh.prices.costOf("gpt-5.4", {.output = 1'000'000}).value(), 17.0);
        const QByteArray args = read(calls_);
        QVERIFY(args.startsWith("--disable "));
        QVERIFY(args.trimmed().endsWith(" https://models.dev/api.json"));
        QVERIFY(!args.contains(config_.path().toUtf8()));
        QCOMPARE(je::updatePrices(config_.path(), curl_).updated, fresh.updated);
        je::openSettings()->setValue(je::kUpdatePricesKey, false);
        QCOMPARE(je::updatePrices(config_.path(), curl_).prices.costOf("gpt-5.4", {.output = 1'000'000}).value(), 17.0);
        QCOMPARE(read(calls_), args);
    }

    void failedUpdateKeepsLastGoodPricesAndWaits() {
        je::openSettings()->setValue(je::kUpdatePricesKey, true);
        const QDateTime yesterday = QDateTime::currentDateTimeUtc().addDays(-2);
        const QJsonObject cache{{"updated", yesterday.toString(Qt::ISODateWithMs)}, {"catalog", QJsonDocument::fromJson(kPrices).object()}};
        const QByteArray saved = QJsonDocument(cache).toJson();
        write(cache_, saved);
        write(response_, "{bad data");
        const auto stale = je::updatePrices(config_.path(), curl_);
        QCOMPARE(stale.updated, yesterday.toLocalTime().date());
        QCOMPARE(stale.prices.costOf("gpt-5.4", {.output = 1'000'000}).value(), 17.0);
        const QByteArray calls = read(calls_);
        QVERIFY(!calls.isEmpty());
        write(response_, kPrices);
        QCOMPARE(je::updatePrices(config_.path(), curl_).updated, stale.updated);
        QCOMPARE(read(calls_), calls);
        QCOMPARE(read(cache_), saved);
    }

    void anotherWindowIsUpdating() {
        je::openSettings()->setValue(je::kUpdatePricesKey, true);
        write(cache_, "broken");
        QLockFile lock(cache_ + ".lock");
        QVERIFY(lock.tryLock());
        const auto fallback = je::updatePrices(config_.path(), curl_);
        QVERIFY(!fallback.updated.isValid());
        QCOMPARE(fallback.prices.costOf("gpt-5.4", {.output = 1'000'000}).value(), 15.0);
        QVERIFY(!QFile::exists(calls_));
        lock.unlock();
        QVERIFY(je::updatePrices(config_.path(), curl_).updated.isValid());
        QCOMPARE(je::cachedPrices(config_.path()).prices.costOf("gpt-5.4", {.output = 1'000'000}).value(), 17.0);
    }

private:
    QTemporaryDir config_;
    QStringList curl_;
    const QString cache_ = config_.filePath("model-prices.json");
    const QString calls_ = config_.filePath("calls");
    const QString response_ = config_.filePath("response");
};

QTEST_GUILESS_MAIN(TestPriceUpdates)
#include "test_price_updates.moc"
