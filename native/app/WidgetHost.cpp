// JEditorWidgets：用 Qt WebEngine 顯示自帶 JavaScript 的 Jupyter 元件（bqplot、地圖…），每個模型經由編輯器接到核心。
// 編輯器本身不載入 WebEngine；這個輔助程式只在使用者打開這類元件時啟動。與編輯器之間是 stdin／stdout 的 JSON 行。
// JEditorWidgets: shows Jupyter widgets that bring their own JavaScript (bqplot, maps…) with Qt WebEngine, each model
// connected to the kernel through the editor. The editor itself never loads WebEngine; this helper starts only when
// the user opens such a widget. It talks to the editor in JSON lines on stdin and stdout.
#include <QApplication>
#include <QDesktopServices>
#include <QFontMetrics>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QScreen>
#include <QWebChannel>
#include <QWebEnginePage>
#include <QWebEngineSettings>
#include <QWebEngineView>

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

// 視窗尺寸以 16 像素行高設計，依介面字型換算，改字型或縮放時跟著變（同 ui/UiMetrics.h，輔助程式不連結 ui）
// The window size is designed for a 16-pixel line height and converted with the UI font, so it follows the font
// and scale (as ui/UiMetrics.h does; the helper does not link the ui library).
constexpr int kDesignLineHeight = 16;
constexpr int kWidth = 900;
constexpr int kHeight = 600;
constexpr qsizetype kMaxLog = 2000;

int scaled(int designPixels) {
    const int line = QFontMetrics(QApplication::font()).height();
    return std::max(1, designPixels * line / kDesignLineHeight);
}

void toEditor(const QJsonObject& object) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

// 頁面上的連結交給系統瀏覽器，元件頁本身不離開 / Links on the page go to the system browser; the widget page stays put.
class WidgetPage final : public QWebEnginePage {
public:
    using QWebEnginePage::QWebEnginePage;

protected:
    bool acceptNavigationRequest(const QUrl& url, NavigationType type, bool isMainFrame) override {
        if (type == NavigationTypeLinkClicked && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http"))) {
            QDesktopServices::openUrl(url);
            return false;
        }
        return !isMainFrame || url.scheme() == QLatin1String("qrc");
    }
};

/// 頁面透過 QWebChannel 看到的物件 / The object the page sees through QWebChannel.
class Host final : public QObject {
    Q_OBJECT

public:
    Host(QString key, QJsonObject spec, QObject* parent) : QObject(parent), key_(std::move(key)), spec_(std::move(spec)) {}

    Q_INVOKABLE QString spec() const { return QString::fromUtf8(QJsonDocument(spec_).toJson(QJsonDocument::Compact)); }
    Q_INVOKABLE void send(const QString& json) { toEditor({{"send", QJsonDocument::fromJson(json.toUtf8()).object()}}); }
    Q_INVOKABLE void ready() { toEditor({{"ready", key_}}); }
    Q_INVOKABLE void log(const QString& text) { toEditor({{"log", text.left(kMaxLog)}}); }

private:
    QString key_;
    QJsonObject spec_;
};

class Windows final : public QObject {
public:
    void handle(const QByteArray& line) {
        const QJsonObject command = QJsonDocument::fromJson(line).object();
        if (command.value("show").isObject()) {
            show(command.value("show").toObject());
        } else if (command.value("eval").isObject() && qEnvironmentVariableIsSet("JEDITOR_WIDGETS_TEST")) {
            // 只給測試用：在元件頁執行一段 JavaScript / Tests only: run a piece of JavaScript in a widget page.
            const QJsonObject request = command.value("eval").toObject();
            if (QPointer<QWebEngineView> view = views_.value(request.value("key").toString())) {
                view->page()->runJavaScript(request.value("script").toString());
            }
        } else if (command.value("comm").isObject()) {
            const QString script = QStringLiteral("window.jeditorReceive && window.jeditorReceive(%1);")
                                       .arg(QString::fromUtf8(QJsonDocument(command.value("comm").toObject()).toJson(QJsonDocument::Compact)));
            for (const auto& view : std::as_const(views_)) {
                if (view) {
                    view->page()->runJavaScript(script);
                }
            }
        }
    }

private:
    void show(const QJsonObject& request) {
        const QString key = request.value("key").toString();
        if (QPointer<QWebEngineView> existing = views_.value(key)) {
            existing->raise();
            existing->activateWindow();
            return;
        }
        auto* view = new QWebEngineView;
        view->setAttribute(Qt::WA_DeleteOnClose);
        auto* page = new WidgetPage(view);
        // 元件模組（例如 bqplot）從 CDN 載入 / Widget modules such as bqplot load from a CDN.
        page->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);
        auto* channel = new QWebChannel(page);
        channel->registerObject(QStringLiteral("host"), new Host(key, request.value("spec").toObject(), page));
        page->setWebChannel(channel);
        view->setPage(page);
        view->setWindowTitle(request.value("title").toString(QStringLiteral("Widget")));
        // 大字型或小螢幕時不超出可用的螢幕範圍 / With a large font or a small screen, stay within the available area.
        view->resize(QSize(scaled(kWidth), scaled(kHeight)).boundedTo(view->screen()->availableSize()));
        connect(view, &QObject::destroyed, this, [key] { toEditor({{"closed", key}}); });
        views_.insert(key, view);
        view->setUrl(QUrl(QStringLiteral("qrc:/webview/widget.html")));
        view->show();
    }

    QHash<QString, QPointer<QWebEngineView>> views_;
};

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    Q_INIT_RESOURCE(webview);
    Windows windows;
    std::thread([&windows] {
        std::string line;
        while (std::getline(std::cin, line)) {
            QMetaObject::invokeMethod(&windows, [&windows, data = QByteArray::fromStdString(line)] { windows.handle(data); },
                                      Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    }).detach();
    return QApplication::exec();
}

#include "WidgetHost.moc"
