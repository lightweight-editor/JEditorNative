#include "app/ElementPicker.h"

#include <QApplication>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;

// 網頁想自己攔截點擊、也想自己觸發點擊；都不該影響挑選 / The page tries to take the click, and to make one of its own. Neither should matter.
const char* const kPage = "<!doctype html><title>Shop</title>"
                          "<meta http-equiv='Content-Security-Policy' content=\"default-src 'none'; style-src 'nonce-a'; script-src 'nonce-a'\">"
                          "<style nonce='a'>body { margin: 0 } button { display: block; width: 200px; height: 50px }</style>"
                          "<form><input type='hidden' name='csrf' value='secret-token'><input type='password' value='secret-word' hidden>"
                          "<button type='button'>One</button><button type='button' class='pay big' data-long='LONG'>Pay <b>now</b></button></form>"
                          "<script nonce='a'>window.clicks = 0; document.addEventListener('click', () => { ++window.clicks; }, true);"
                          "setInterval(() => document.querySelector('button').click(), 20);</script>";

/// 滑鼠事件由裡面的元件處理 / The inner widget handles the mouse.
QWidget* inside(QWebEngineView& view) {
    return view.focusProxy() != nullptr ? view.focusProxy() : &view;
}

}  // namespace

class TestElementPicker : public QObject {
    Q_OBJECT

private slots:
    void aClickedElementIsDescribedWithTheComment() {
        QWidget window;
        window.resize(600, 400);
        auto* layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* view = new QWebEngineView(&window);
        QList<QJsonObject> sent;
        auto* picker = new je::ElementPicker(view, {"Click", "What?", "Send", "Cancel"}, [&sent](const QJsonObject& element) { sent.append(element); }, &window);
        QList<bool> changes;
        picker->onChanged([&changes](bool active) { changes.append(active); });
        layout->addWidget(picker);
        layout->addWidget(view, 1);
        window.show();
        QSignalSpy loaded(view, &QWebEngineView::loadFinished);
        view->setHtml(QString::fromUtf8(kPage).replace("LONG", QString(5000, u'x')));
        if (!loaded.wait(kTimeoutMs) || !loaded.first().first().toBool()) {
            QSKIP("no web page can be shown here");
        }
        QTRY_VERIFY_WITH_TIMEOUT(view->title() == "Shop", kTimeoutMs);

        picker->start();
        QVERIFY(picker->isActive() && picker->isVisible());
        auto* comment = picker->findChild<QLineEdit*>("elementComment");
        QVERIFY(!comment->isVisible());
        // 網頁一直自己點第一個按鈕，但那不是使用者點的 / The page keeps clicking the first button, but that is not the user.
        QTest::qWait(500);
        QVERIFY(!comment->isVisible());
        const auto click = [view] { QTest::mouseClick(inside(*view), Qt::LeftButton, {}, QPoint(20, 70)); };
        QElapsedTimer time;
        time.start();
        while (!comment->isVisible() && time.elapsed() < kTimeoutMs) {
            click();
            QTest::qWait(300);
        }
        QVERIFY(comment->isVisible());
        comment->setText("Make it green");
        picker->findChild<QToolButton*>("elementSend")->click();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(changes, (QList<bool>{true, false}));
        QVERIFY(!picker->isVisible());
        const QJsonObject element = sent.first();
        QCOMPARE(element.value("comment").toString(), QString("Make it green"));
        const QString selector = element.value("selector").toString();
        QVERIFY2(selector == "button.pay.big" || selector == "b", qPrintable(selector));
        QCOMPARE(element.value("title").toString(), QString("Shop"));
        QVERIFY(element.value("width").toInt() > 0);
        QVERIFY(element.value("html").toString().size() < 1000);

        // 表單整個也看一次：隱藏與密碼欄位的值不能帶出去 / The whole form as well: the values of hidden and password fields must stay.
        QString html;
        view->page()->runJavaScript("document.querySelectorAll('button').forEach((one) => one.remove()); document.forms[0].style.height = '300px'; 1",
                                    [&html](const QVariant&) { html = "ready"; });
        QTRY_COMPARE_WITH_TIMEOUT(html, QString("ready"), kTimeoutMs);
        picker->start();
        time.restart();
        while (!comment->isVisible() && time.elapsed() < kTimeoutMs) {
            click();
            QTest::qWait(300);
        }
        QTest::keyClick(comment, Qt::Key_Return);
        QCOMPARE(sent.size(), 2);
        html = sent.last().value("html").toString();
        QVERIFY2(html.startsWith("<form") && html.contains("csrf"), qPrintable(html));
        QVERIFY2(!html.contains("secret"), qPrintable(html));
    }

    void escapeAndLeavingThePageEndIt() {
        QWidget window;
        auto* view = new QWebEngineView(&window);
        view->resize(400, 300);
        je::ElementPicker picker(view, {"Click", "What?", "Send", "Cancel"}, [](const QJsonObject&) {}, &window);
        window.show();
        QSignalSpy loaded(view, &QWebEngineView::loadFinished);
        view->setHtml("<title>A</title><p>text</p>");
        if (!loaded.wait(kTimeoutMs) || !loaded.first().first().toBool()) {
            QSKIP("no web page can be shown here");
        }
        picker.start();
        QTest::qWait(300);
        QTest::keyClick(inside(*view), Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!picker.isActive(), kTimeoutMs);
        picker.start();
        QVERIFY(picker.isActive());
        view->setHtml("<title>B</title>");
        QTRY_VERIFY_WITH_TIMEOUT(!picker.isActive(), kTimeoutMs);
    }
};

int main(int argc, char** argv) {
    // 測試沒有真正的畫面，不能用顯示卡 / The tests have no real screen, so the graphics card is out of reach.
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", "--disable-gpu");
    qputenv("QT_QUICK_BACKEND", "software");
    QApplication app(argc, argv);
    TestElementPicker test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_element_picker.moc"
