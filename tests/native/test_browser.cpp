#include "core/BrowserAddress.h"
#include "ui/BrowserClient.h"
#include "ui/MediaPlayerClient.h"

#include <QtTest>

namespace {

QString target(const QString& typed) {
    return je::browserTarget(typed, QStringLiteral("https://search.test/?q=")).toString(QUrl::FullyEncoded);
}

}  // namespace

class TestBrowser : public QObject {
    Q_OBJECT

private slots:
    void opensAddressesAndSearchesTheRest() {
        QCOMPARE(target("example.com"), QStringLiteral("https://example.com"));
        QCOMPARE(target("  docs.python.org/3/library  "), QStringLiteral("https://docs.python.org/3/library"));
        QCOMPARE(target("https://a.test/b?x=1"), QStringLiteral("https://a.test/b?x=1"));
        QCOMPARE(target("about:blank"), QStringLiteral("about:blank"));
        // 本機的開發伺服器用 http / Local development servers use http.
        QCOMPARE(target("localhost:8000/app"), QStringLiteral("http://localhost:8000/app"));
        QCOMPARE(target("127.0.0.1:5000"), QStringLiteral("http://127.0.0.1:5000"));
        QCOMPARE(target("python list sort"), QStringLiteral("https://search.test/?q=python%20list%20sort"));
        QCOMPARE(target("c++"), QStringLiteral("https://search.test/?q=c%2B%2B"));
        QCOMPARE(target("foo"), QStringLiteral("https://search.test/?q=foo"));
        QVERIFY(!je::browserTarget(QStringLiteral("   ")).isValid());
    }

    void neverRunsCodeFromTheAddressBar() {
        QCOMPARE(target("javascript:alert(1)"), QStringLiteral("https://search.test/?q=javascript%3Aalert%281%29"));
        QCOMPARE(target("data:text/html,<b>x</b>"), QStringLiteral("https://search.test/?q=data%3Atext%2Fhtml%2C%3Cb%3Ex%3C%2Fb%3E"));
        QVERIFY(target("ftp://files.test").startsWith(QStringLiteral("https://search.test/")));
    }

    void sendsTranslatedTextAndHomePageAtStart() {
        const QJsonObject setup = je::BrowserClient::setup();
        QCOMPARE(setup.value("home").toString(), QString::fromLatin1(je::kBrowserHomePage));
        QCOMPARE(setup.value("search").toString(), QString::fromLatin1(je::kBrowserSearchPrefix));
        const QJsonObject labels = setup.value("labels").toObject();
        for (const char* key : {"title", "back", "forward", "reload", "newTab", "address", "find", "previous", "next",
                                "closeFind", "noMatches", "matches", "saveDownload", "downloading",
                                "downloadingPercent", "downloaded", "downloadFailed", "downloadCancelled"}) {
            QVERIFY2(!labels.value(QLatin1String(key)).toString().isEmpty(), key);
        }
    }

    void reportsAMissingHelperSoTheEditorFallsBack() {
        // 測試程式旁邊沒有輔助程式；Unix 上不存在的路徑要等事件迴圈才回報失敗，所以用找不到的情況測
        // No helper sits beside the test program; on Unix a missing path fails only in the event loop, so the
        // not-found case is what is tested.
        if (!je::BrowserClient::helperPath().isEmpty() || !je::MediaPlayerClient::helperPath().isEmpty()) {
            QSKIP("A helper is installed beside the test program.");
        }
        je::BrowserClient browser;
        QVERIFY(!browser.open());
        QVERIFY(!browser.running());
        QVERIFY(!browser.open(QUrl(QStringLiteral("https://example.com"))));
        je::MediaPlayerClient media;
        QVERIFY(!media.open(QStringLiteral("song.mp3")));
        QVERIFY(!media.running());
    }
};

QTEST_MAIN(TestBrowser)
#include "test_browser.moc"
