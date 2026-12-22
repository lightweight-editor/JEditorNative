#include "core/BrowserAddress.h"
#include "ui/BrowserClient.h"
#include "ui/HelperProcess.h"
#include "ui/MediaPlayerClient.h"

#include <QApplication>
#include <QProcessEnvironment>
#include <QtTest>

namespace {

QString target(const QString& typed) {
    return je::browserTarget(typed, QStringLiteral("https://search.test/?q=")).toString(QUrl::FullyEncoded);
}

}  // namespace

// 測試程式自己當輔助程式：環境變數有值時以那個代碼立刻結束 / The test program doubles as the helper: with this
// variable set it ends at once with that exit code.
constexpr char kHelperExitCode[] = "JEDITOR_TEST_HELPER_EXIT";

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

    // 輔助程式在這台電腦上起不來（缺函式庫、不允許沙箱）時要通知編輯器改用系統的程式，而且不再重試
    // A helper that cannot run on this machine (a missing library, a forbidden sandbox) is reported so the editor uses
    // the system's program instead, and it is not tried again.
    void reportsAHelperThatFailsAtStartup() {
        qputenv(kHelperExitCode, "3");
        const QUrl url(QStringLiteral("https://example.com"));
        je::BrowserClient browser(nullptr, QCoreApplication::applicationFilePath());
        QSignalSpy browserFailed(&browser, &je::BrowserClient::failed);
        QVERIFY(browser.open(url));
        QTRY_COMPARE(browserFailed.size(), 1);
        QCOMPARE(browserFailed.first().first().toUrl(), url);
        QVERIFY(!browser.running());
        QVERIFY(!browser.open(url));

        je::MediaPlayerClient media(nullptr, QCoreApplication::applicationFilePath());
        QSignalSpy mediaFailed(&media, &je::MediaPlayerClient::failed);
        QVERIFY(media.open(QStringLiteral("song.mp3")));
        QTRY_COMPARE(mediaFailed.size(), 1);
        QCOMPARE(mediaFailed.first().first().toString(), QStringLiteral("song.mp3"));
        QVERIFY(!media.open(QStringLiteral("song.mp3")));
        qunsetenv(kHelperExitCode);
    }

    // 使用者關掉瀏覽器是正常結束，下次照樣能開 / Closing the browser is a normal end; it opens again next time.
    void aClosedBrowserIsNotAFailure() {
        qputenv(kHelperExitCode, "0");
        je::BrowserClient browser(nullptr, QCoreApplication::applicationFilePath());
        QSignalSpy failed(&browser, &je::BrowserClient::failed);
        QVERIFY(browser.open());
        QTRY_VERIFY(!browser.running());
        QCOMPARE(failed.size(), 0);
        QVERIFY(browser.open());
        QTRY_VERIFY(!browser.running());
        qunsetenv(kHelperExitCode);
    }

    void helpersDoNotInheritAnotherQtsPlugins() {
        qputenv("QT_PLUGIN_PATH", "/usr/lib/qt6/plugins");
        const QProcessEnvironment environment = je::HelperProcess::environment();
        QVERIFY(!environment.contains(QStringLiteral("QT_PLUGIN_PATH")));
        QVERIFY(!environment.contains(QStringLiteral("QT_QPA_PLATFORM")));
        qunsetenv("QT_PLUGIN_PATH");
    }
};

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsSet(kHelperExitCode)) {
        return qEnvironmentVariableIntValue(kHelperExitCode);
    }
    QApplication app(argc, argv);
    TestBrowser test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_browser.moc"
