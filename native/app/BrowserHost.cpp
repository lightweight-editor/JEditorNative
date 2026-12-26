// JEditorBrowser：有分頁的網頁瀏覽器（網址列兼搜尋、上一頁、下一頁、重新載入、頁內搜尋、下載），對應 JEDITOR 的內嵌瀏覽器。
// 點選的元素以一行 {"element": {...}} 寫到 stdout。
// 編輯器本身不載入 WebEngine；這個輔助程式只在使用者打開瀏覽器時啟動，視窗關掉就結束，所以只在開著的時候佔記憶體。
// 與編輯器之間是 stdin 的 JSON 行：{"setup": {...}} 先送介面文字與首頁，之後每個 {"open": 網址} 開一個新分頁。
// JEditorBrowser: a tabbed web browser (address bar that also searches, back, forward, reload, find in page,
// downloads), the counterpart of JEDITOR's embedded browser. The editor itself never loads WebEngine; this helper
// starts only when the user opens the browser and ends when its window closes, so it uses memory only while open.
// It talks to the editor in JSON lines on stdin: {"setup": {...}} first brings the interface text and home page,
// then each {"open": url} opens a new tab. An element that the user picked goes to stdout as a line {"element": {...}}.
#include "app/ElementPicker.h"
#include "core/BrowserAddress.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QScreen>
#include <QShortcut>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWebEngineDownloadRequest>
#include <QWebEngineFindTextResult>
#include <QWebEngineHistory>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineView>

#include <algorithm>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

// 視窗尺寸以 16 像素行高設計，依介面字型換算（同 ui/UiMetrics.h，輔助程式不連結 ui）
// The window size is designed for a 16-pixel line height and converted with the UI font (as ui/UiMetrics.h does;
// the helper does not link the ui library).
constexpr int kDesignLineHeight = 16;
constexpr int kWidth = 1100;
constexpr int kHeight = 760;
constexpr int kTabTitleChars = 24;
constexpr int kStatusMs = 8000;
constexpr int kPercent = 100;
// 背景分頁五分鐘沒看就照 Chromium 的建議凍結，之後再捨棄，切回來時才重新載入，省下背景分頁的記憶體
// A background tab unseen for five minutes is frozen as Chromium recommends and later discarded, reloading only when
// shown again, which frees the memory of background tabs.
constexpr int kBackgroundDelayMs = 5 * 60 * 1000;
// 同一個網站的分頁共用一個繪製處理程序，而不是每個分頁各一個 / Tabs of one site share a renderer process instead
// of one each.
constexpr char kProcessPerSite[] = "--process-per-site";

// 和瀏覽器開發工具的「檢查元素」相同 / The same as Inspect Element in a browser's developer tools.
constexpr QKeyCombination kPickKeys = Qt::CTRL | Qt::SHIFT | Qt::Key_C;

int scaled(int designPixels) {
    const int line = QFontMetrics(QApplication::font()).height();
    return std::max(1, designPixels * line / kDesignLineHeight);
}

/// 編輯器送來的設定 / The setup sent by the editor.
struct Setup {
    QJsonObject labels;
    QUrl home{QString::fromLatin1(je::kBrowserHomePage)};
    QString search = QString::fromLatin1(je::kBrowserSearchPrefix);
    qint64 editor = 0;

    QString label(const char* key, const char* fallback) const {
        return labels.value(QLatin1String(key)).toString(QString::fromUtf8(fallback));
    }
};

QToolButton* button(const QString& text, QWidget* parent) {
    auto* result = new QToolButton(parent);
    result->setText(text);
    result->setToolTip(text);
    result->setAutoRaise(true);
    return result;
}

/// 把點選的元素寫給編輯器，並讓它的視窗可以到前面 / Writes the picked element to the editor and lets its window come forward.
void sendElement([[maybe_unused]] const Setup& setup, const QJsonObject& element) {
#ifdef _WIN32
    AllowSetForegroundWindow(static_cast<DWORD>(setup.editor));
#endif
    const std::string line = QJsonDocument(QJsonObject{{"element", element}}).toJson(QJsonDocument::Compact).toStdString();
    std::cout << line << '\n' << std::flush;
}

/// 網頁要開新視窗（target="_blank"、window.open）時改開新分頁 / When a page asks for a new window (target="_blank",
/// window.open), a new tab opens instead.
class TabView final : public QWebEngineView {
public:
    using Opener = std::function<QWebEngineView*()>;

    TabView(Opener opener, QWidget* parent) : QWebEngineView(parent), opener_(std::move(opener)) {}

protected:
    QWebEngineView* createWindow(QWebEnginePage::WebWindowType /*type*/) override { return opener_(); }

private:
    Opener opener_;
};

/// 一個分頁：工具列、網頁與頁內搜尋列 / One tab: the toolbar, the page and the find bar.
class BrowserTab final : public QWidget {
public:
    BrowserTab(const Setup& setup, TabView::Opener opener, QWidget* parent)
        : QWidget(parent), setup_(setup), view_(new TabView(std::move(opener), this)) {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        picker_ = new je::ElementPicker(view_, {setup_.label("pickHint", "Click an element of the page. Esc cancels."), setup_.label("pickComment", "What should change?"),
                                                setup_.label("pickSend", "Send to Agent"), setup_.label("pickCancel", "Cancel")},
                                        [this](const QJsonObject& element) { sendElement(setup_, element); }, this);
        layout->addWidget(makeToolbar());
        layout->addWidget(picker_);
        layout->addWidget(view_, 1);
        layout->addWidget(makeFindBar());
        restInBackground();
    }

    QWebEngineView* view() const { return view_; }

    void load(const QString& typed) {
        if (const QUrl url = je::browserTarget(typed, setup_.search); url.isValid()) {
            view_->setUrl(url);
            view_->setFocus();
        }
    }

    void focusAddress() {
        address_->setFocus();
        address_->selectAll();
    }

    void togglePicker() { picker_->isActive() ? picker_->stop() : picker_->start(); }

    void showFind() {
        findBar_->show();
        findText_->setFocus();
        findText_->selectAll();
    }

private:
    QWidget* makeToolbar() {
        auto* bar = new QWidget(this);
        auto* row = new QHBoxLayout(bar);
        auto* back = button(setup_.label("back", "Back"), bar);
        auto* forward = button(setup_.label("forward", "Forward"), bar);
        auto* reload = button(setup_.label("reload", "Reload"), bar);
        address_ = new QLineEdit(bar);
        address_->setPlaceholderText(setup_.label("address", "Search or enter an address"));
        address_->setClearButtonEnabled(true);
        row->addWidget(back);
        row->addWidget(forward);
        row->addWidget(reload);
        row->addWidget(address_, 1);
        auto* pick = button(setup_.label("pick", "Comment on an Element"), bar);
        pick->setObjectName(QStringLiteral("pickElement"));
        pick->setToolTip(pick->text() + QStringLiteral(" (") + QKeySequence(kPickKeys).toString(QKeySequence::NativeText) + u')');
        pick->setCheckable(true);
        row->addWidget(pick);
        // 狀態只由挑選工具決定，按鈕跟著它 / Only the picker decides the state, and the button follows it.
        connect(pick, &QToolButton::clicked, this, [this, pick] {
            togglePicker();
            pick->setChecked(picker_->isActive());
        });
        picker_->onChanged([pick](bool active) { pick->setChecked(active); });
        connect(back, &QToolButton::clicked, view_, &QWebEngineView::back);
        connect(forward, &QToolButton::clicked, view_, &QWebEngineView::forward);
        connect(reload, &QToolButton::clicked, view_, &QWebEngineView::reload);
        connect(address_, &QLineEdit::returnPressed, this, [this] { load(address_->text()); });
        connect(view_, &QWebEngineView::urlChanged, this, [this](const QUrl& url) {
            // 使用者正在打字時不蓋掉他的文字 / Do not overwrite what the user is typing.
            if (!address_->hasFocus()) {
                address_->setText(url.toDisplayString());
            }
        });
        const auto updateHistory = [this, back, forward] {
            back->setEnabled(view_->history()->canGoBack());
            forward->setEnabled(view_->history()->canGoForward());
        };
        connect(view_, &QWebEngineView::loadFinished, this, updateHistory);
        connect(view_, &QWebEngineView::urlChanged, this, updateHistory);
        updateHistory();
        return bar;
    }

    QWidget* makeFindBar() {
        findBar_ = new QWidget(this);
        auto* row = new QHBoxLayout(findBar_);
        findText_ = new QLineEdit(findBar_);
        findText_->setPlaceholderText(setup_.label("find", "Find in page"));
        auto* previous = button(setup_.label("previous", "Previous Match"), findBar_);
        auto* next = button(setup_.label("next", "Next Match"), findBar_);
        auto* close = button(setup_.label("closeFind", "Close"), findBar_);
        findResult_ = new QLabel(findBar_);
        row->addWidget(findText_, 1);
        row->addWidget(findResult_);
        row->addWidget(previous);
        row->addWidget(next);
        row->addWidget(close);
        connect(findText_, &QLineEdit::textChanged, this, [this] { find(false); });
        connect(findText_, &QLineEdit::returnPressed, this, [this] { find(false); });
        connect(previous, &QToolButton::clicked, this, [this] { find(true); });
        connect(next, &QToolButton::clicked, this, [this] { find(false); });
        connect(close, &QToolButton::clicked, this, [this] { hideFind(); });
        auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), findBar_);
        escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape, &QShortcut::activated, this, [this] { hideFind(); });
        connect(view_->page(), &QWebEnginePage::findTextFinished, this, [this](const QWebEngineFindTextResult& result) {
            showFindResult(result);
        });
        findBar_->hide();
        return findBar_;
    }

    void find(bool backward) {
        QWebEnginePage::FindFlags flags;
        if (backward) {
            flags |= QWebEnginePage::FindBackward;
        }
        view_->findText(findText_->text(), flags);
        if (findText_->text().isEmpty()) {
            findResult_->clear();
        }
    }

    void showFindResult(const QWebEngineFindTextResult& result) {
        if (findText_->text().isEmpty()) {
            findResult_->clear();
        } else if (result.numberOfMatches() == 0) {
            findResult_->setText(setup_.label("noMatches", "No matches"));
        } else {
            findResult_->setText(setup_.label("matches", "%1 of %2").arg(result.activeMatch()).arg(result.numberOfMatches()));
        }
    }

    void hideFind() {
        view_->findText(QString());
        findResult_->clear();
        findBar_->hide();
        view_->setFocus();
    }

    // Chromium 依分頁是否可見、是否在播放聲音等建議凍結或捨棄；等一段時間才照做，短暫切走的分頁不受影響。
    // 分頁再次顯示時 WebEngine 自動回到 Active。
    // Chromium recommends freezing or discarding from whether the tab is visible, playing sound and so on; the advice
    // is followed only after a delay, so a tab left briefly is unaffected. WebEngine returns a tab shown again to
    // Active by itself.
    void restInBackground() {
        auto* timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(kBackgroundDelayMs);
        QWebEnginePage* page = view_->page();
        connect(page, &QWebEnginePage::recommendedStateChanged, timer, [timer](QWebEnginePage::LifecycleState state) {
            if (state == QWebEnginePage::LifecycleState::Active) {
                timer->stop();
            } else {
                timer->start();
            }
        });
        connect(timer, &QTimer::timeout, page, [page] {
            if (page->recommendedState() != QWebEnginePage::LifecycleState::Active) {
                page->setLifecycleState(page->recommendedState());
            }
        });
    }

    const Setup& setup_;
    TabView* view_;
    je::ElementPicker* picker_ = nullptr;
    QLineEdit* address_ = nullptr;
    QWidget* findBar_ = nullptr;
    QLineEdit* findText_ = nullptr;
    QLabel* findResult_ = nullptr;
};

/// 瀏覽器視窗：分頁與下載狀態 / The browser window: the tabs and the download status.
class BrowserWindow final : public QWidget {
public:
    explicit BrowserWindow(const Setup& setup) : setup_(setup), tabs_(new QTabWidget(this)), status_(new QLabel(this)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(setup_.label("title", "Web Browser"));
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        tabs_->setTabsClosable(true);
        tabs_->setMovable(true);
        tabs_->setDocumentMode(true);
        auto* newTab = button(QStringLiteral("+"), tabs_);
        newTab->setToolTip(setup_.label("newTab", "New Tab"));
        tabs_->setCornerWidget(newTab, Qt::TopRightCorner);
        layout->addWidget(tabs_, 1);
        layout->addWidget(status_);
        status_->hide();
        connect(newTab, &QToolButton::clicked, this, [this] { addTab(setup_.home); });
        connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });
        connect(QWebEngineProfile::defaultProfile(), &QWebEngineProfile::downloadRequested, this,
                [this](QWebEngineDownloadRequest* request) { download(request); });
        addShortcuts();
        resize(QSize(scaled(kWidth), scaled(kHeight)).boundedTo(screen()->availableSize()));
    }

    BrowserTab* addTab(const QUrl& url) {
        auto* tab = new BrowserTab(setup_, [this] { return addTab({})->view(); }, tabs_);
        const int index = tabs_->addTab(tab, setup_.label("newTab", "New Tab"));
        connect(tab->view(), &QWebEngineView::titleChanged, this, [this, tab](const QString& title) {
            const int at = tabs_->indexOf(tab);
            tabs_->setTabText(at, title.size() > kTabTitleChars ? title.left(kTabTitleChars) + u'…' : title);
            tabs_->setTabToolTip(at, title);
        });
        tabs_->setCurrentIndex(index);
        if (url.isValid()) {
            tab->view()->setUrl(url);
        } else {
            tab->focusAddress();
        }
        return tab;
    }

private:
    void addShortcuts() {
        const auto add = [this](const QKeySequence& keys, const std::function<void(BrowserTab*)>& action) {
            connect(new QShortcut(keys, this), &QShortcut::activated, this, [this, action] {
                // 最後一個分頁關掉、視窗正在關時沒有目前分頁 / There is no current tab while the window closes.
                if (auto* tab = static_cast<BrowserTab*>(tabs_->currentWidget())) {
                    action(tab);
                }
            });
        };
        add(QKeySequence::AddTab, [this](BrowserTab*) { addTab(setup_.home); });
        add(QKeySequence::Close, [this](BrowserTab*) { closeTab(tabs_->currentIndex()); });
        add(QKeySequence::Find, [](BrowserTab* tab) { tab->showFind(); });
        add(QKeySequence(Qt::CTRL | Qt::Key_L), [](BrowserTab* tab) { tab->focusAddress(); });
        add(QKeySequence(kPickKeys), [](BrowserTab* tab) { tab->togglePicker(); });
        add(QKeySequence::Refresh, [](BrowserTab* tab) { tab->view()->reload(); });
        add(QKeySequence::Back, [](BrowserTab* tab) { tab->view()->back(); });
        add(QKeySequence::Forward, [](BrowserTab* tab) { tab->view()->forward(); });
    }

    void closeTab(int index) {
        QWidget* tab = tabs_->widget(index);
        tabs_->removeTab(index);
        // 分頁的網頁處理程序在這裡釋放；最後一個分頁關掉就關視窗，整個輔助程式跟著結束
        // The tab's renderer is released here; closing the last tab closes the window, and the helper ends with it.
        tab->deleteLater();
        if (tabs_->count() == 0) {
            close();
        }
    }

    void download(QWebEngineDownloadRequest* request) {
        const QString suggested = QDir(request->downloadDirectory()).filePath(request->downloadFileName());
        const QString path = QFileDialog::getSaveFileName(this, setup_.label("saveDownload", "Save Download"), suggested);
        if (path.isEmpty()) {
            request->cancel();
            return;
        }
        const QFileInfo target(path);
        request->setDownloadDirectory(target.absolutePath());
        request->setDownloadFileName(target.fileName());
        connect(request, &QWebEngineDownloadRequest::receivedBytesChanged, this, [this, request] { showDownload(request); });
        connect(request, &QWebEngineDownloadRequest::stateChanged, this, [this, request] { showDownload(request); });
        request->accept();
        showDownload(request);
    }

    void showDownload(QWebEngineDownloadRequest* request) {
        const QString name = request->downloadFileName();
        QString text;
        switch (request->state()) {
        case QWebEngineDownloadRequest::DownloadCompleted:
            text = setup_.label("downloaded", "Downloaded %1").arg(name);
            break;
        case QWebEngineDownloadRequest::DownloadCancelled:
            text = setup_.label("downloadCancelled", "Download cancelled: %1").arg(name);
            break;
        case QWebEngineDownloadRequest::DownloadInterrupted:
            text = setup_.label("downloadFailed", "Download failed: %1").arg(name + QStringLiteral(" (") + request->interruptReasonString() + u')');
            break;
        default:
            text = request->totalBytes() > 0
                       ? setup_.label("downloadingPercent", "Downloading %1 (%2%)").arg(name).arg(request->receivedBytes() * kPercent / request->totalBytes())
                       : setup_.label("downloading", "Downloading %1…").arg(name);
            break;
        }
        status_->setText(text);
        status_->show();
        if (request->isFinished()) {
            QTimer::singleShot(kStatusMs, status_, [label = QPointer<QLabel>(status_), text] {
                if (label && label->text() == text) {
                    label->hide();
                }
            });
        }
    }

    const Setup& setup_;
    QTabWidget* tabs_;
    QLabel* status_;
};

class Controller final : public QObject {
public:
    void handle(const QByteArray& line) {
        const QJsonObject command = QJsonDocument::fromJson(line).object();
        if (command.value("setup").isObject()) {
            applySetup(command.value("setup").toObject());
        } else if (command.contains("open")) {
            open(command.value("open").toString());
        }
    }

private:
    void applySetup(const QJsonObject& setup) {
        setup_.labels = setup.value("labels").toObject();
        setup_.editor = setup.value("editor").toInteger();
        if (const QUrl home(setup.value("home").toString()); home.isValid() && !home.isEmpty()) {
            setup_.home = home;
        }
        if (const QString search = setup.value("search").toString(); !search.isEmpty()) {
            setup_.search = search;
        }
    }

    void open(const QString& address) {
        if (!window_) {
            window_ = new BrowserWindow(setup_);
        }
        // 編輯器送來的網址也走網址列的規則，只開允許的 scheme / The editor's URL goes through the address bar's rules
        // too, so only the allowed schemes open.
        const QUrl url = address.isEmpty() ? setup_.home : je::browserTarget(address, setup_.search);
        window_->addTab(url.isValid() ? url : setup_.home);
        window_->show();
        window_->raise();
        window_->activateWindow();
    }

    Setup setup_;
    QPointer<BrowserWindow> window_;
};

void preferFewerProcesses() {
    QByteArray flags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
    if (!flags.contains(kProcessPerSite)) {
        flags.append(' ').append(kProcessPerSite);
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags.trimmed());
    }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    // WebEngine 讀旗標的時機在建立 QApplication 之後，所以要先設好 / WebEngine reads the flags once QApplication
    // exists, so they are set first.
    preferFewerProcesses();
    QApplication app(argc, argv);
    Controller controller;
    std::thread([&controller] {
        std::string line;
        while (std::getline(std::cin, line)) {
            QMetaObject::invokeMethod(&controller, [&controller, data = QByteArray::fromStdString(line)] { controller.handle(data); },
                                      Qt::QueuedConnection);
        }
        // 編輯器結束（輸入關閉）時瀏覽器跟著關 / The browser closes when the editor ends (its input closes).
        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    }).detach();
    return QApplication::exec();
}
