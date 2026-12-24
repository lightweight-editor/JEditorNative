#include "ui/HttpClient.h"

#include "core/HttpHandlers.h"
#include "core/ProcessCleanup.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/HttpClientPanel.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPolygonF>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kRefreshDelayMs = 400;
constexpr double kTriangleRatio = 0.55;
// 標頭與轉址的回應標頭可以超出本文上限這麼多 / Headers, redirects included, may exceed the body cap by this much.
constexpr qsizetype kHeaderAllowance = qsizetype{1024} * 1024;
constexpr qsizetype kMaxErrorBytes = qsizetype{64} * 1024;
// 工具視窗只顯示這麼多字，完整的本文用「在編輯器開啟」看 / The tool window shows this much; Open in Editor shows all.
constexpr qsizetype kMaxDisplayBytes = qsizetype{1024} * 1024;
constexpr qsizetype kMaxPreviewBytes = qsizetype{4} * 1024 * 1024;
constexpr double kBannerTint = 0.12;
constexpr int kBannerPaddingX = 8;
constexpr int kBannerPaddingY = 4;
constexpr char kEnvironmentKey[] = "httpClient/environment";
constexpr char kLanguageId[] = "http";
constexpr char kGutterName[] = "httpRunGutter";
const QColor kRunColour(0x5f, 0xb8, 0x65);

QColor blend(const QColor& base, const QColor& tint, double amount) {
    const auto mix = [amount](int from, int to) { return qRound(from + (to - from) * amount); };
    return QColor(mix(base.red(), tint.red()), mix(base.green(), tint.green()), mix(base.blue(), tint.blue()));
}

struct PrepareInput {
    QString filePath;
    QString projectRoot;
    QString text;
    QList<int> indexes;
    QString environment;
    bool findCurl = false;
};

struct PrepareOutput {
    QList<HttpRequestBlock> requests;
    QHash<QString, QString> variables;
    QString curl;
};

PrepareOutput prepareRequests(const PrepareInput& input) {
    PrepareOutput output;
    if (input.findCurl) {
        output.curl = findSystemCurl(input.projectRoot);
    }
    const HttpFile file = parseHttpFile(input.text);
    const HttpEnvironments environments = loadHttpEnvironments(input.filePath, input.projectRoot);
    output.variables = httpVariablesFor(environments, input.environment, file.variables);
    for (const int index : input.indexes) {
        if (index >= 0 && index < file.requests.size()) {
            output.requests.append(file.requests.at(index));
        }
    }
    return output;
}

struct ExchangeInput {
    PreparedHttpRequest request;
    QStringList arguments;
    QByteArray output;
    QByteArray errors;
    QDateTime time;
    qint64 durationMs = 0;
    int exitCode = 0;
    bool crashed = false;
    bool truncated = false;
    QString directory;
};

struct ExchangeView {
    HttpHistoryEntry entry;
    QString text;
    QImage image;
    QList<HttpHandlerChange> changes;
};

QString bodyText(HttpBodyKind kind, const QByteArray& body, qint64 size) {
    if (kind == HttpBodyKind::Image || kind == HttpBodyKind::Binary) {
        return HttpClient::tr("%1 bytes of binary data.").arg(size);
    }
    QString text = QString::fromUtf8(body.left(kMaxDisplayBytes));
    if (body.size() > kMaxDisplayBytes) {
        text += u'\n' + HttpClient::tr("(Cut off here; open the response in the editor to see all of it.)");
    }
    return text;
}

HttpBodyKind kindForFile(const QString& name) {
    static const QSet<QString> images{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("gif"),
                                      QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("ico")};
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (images.contains(suffix)) {
        return HttpBodyKind::Image;
    }
    return suffix == QLatin1String("bin") ? HttpBodyKind::Binary : HttpBodyKind::Text;
}

QString curlError(const ExchangeInput& input) {
    if (!input.request.error.isEmpty()) {
        return input.request.error;
    }
    if (input.truncated) {
        return HttpClient::tr("The response is larger than 10 MB and was cut off.");
    }
    if (input.exitCode == 0 && !input.crashed) {
        return {};
    }
    const QString message = QString::fromUtf8(input.errors).trimmed();
    return message.isEmpty() ? HttpClient::tr("curl stopped with exit code %1.").arg(input.exitCode) : message;
}

HttpHistoryEntry baseEntry(const ExchangeInput& input) {
    HttpHistoryEntry entry;
    entry.time = input.time;
    entry.title = input.request.title;
    entry.method = input.request.method;
    entry.url = input.request.url;
    entry.requestHeaders = input.request.headers;
    entry.durationMs = input.durationMs;
    entry.notes = input.request.warnings;
    if (!input.arguments.isEmpty()) {
        // 命令列只在這裡顯示，憑證已遮住 / The command line is shown only here, credentials masked.
        entry.notes.prepend(httpDisplayCommand(QStringLiteral("curl"), input.arguments));
    }
    entry.error = curlError(input);
    return entry;
}

ExchangeView completeExchangeWork(const ExchangeInput& input) {
    ExchangeView view{baseEntry(input), {}, {}, {}};
    QByteArray stored;
    HttpBodyKind kind = HttpBodyKind::Text;
    const std::optional<HttpResponseData> response =
        input.request.error.isEmpty() ? parseCurlResponse(input.output) : std::nullopt;
    if (response) {
        view.entry.status = response->status;
        view.entry.statusLine = response->statusLine();
        view.entry.responseHeaders = response->headers;
        view.entry.size = response->body.size();
        const QString type = httpHeaderValue(response->headers, QStringLiteral("Content-Type"));
        kind = httpBodyKind(type, response->body);
        stored = httpDisplayBody(kind, response->body);
        view.entry.bodyFile = httpBodyExtension(kind, type);
        if (kind == HttpBodyKind::Image && response->body.size() <= kMaxPreviewBytes) {
            view.image = QImage::fromData(response->body);
        }
        if (!input.request.responseHandler.isEmpty() && view.entry.error.isEmpty()) {
            const HttpHandlerResult handled = runHttpHandler(input.request.responseHandler, *response);
            view.changes = handled.changes;
            view.entry.notes += handled.notes;
        }
    } else if (view.entry.error.isEmpty()) {
        view.entry.error = HttpClient::tr("curl returned no HTTP response.");
    }
    if (const QString error = appendHttpHistory(input.directory, &view.entry, stored); !error.isEmpty()) {
        view.entry.notes.append(HttpClient::tr("The response was not saved: %1").arg(error));
    }
    view.text = httpExchangeText(view.entry, bodyText(kind, stored, view.entry.size));
    return view;
}

ExchangeView loadEntryWork(const QString& directory, const HttpHistoryEntry& entry) {
    ExchangeView view{entry, {}, {}, {}};
    QByteArray body;
    HttpBodyKind kind = HttpBodyKind::Text;
    if (!entry.bodyFile.isEmpty()) {
        QFile file(QDir(directory).filePath(entry.bodyFile));
        kind = kindForFile(entry.bodyFile);
        if (file.open(QIODevice::ReadOnly)) {
            body = file.read(qMax(kMaxDisplayBytes, kMaxPreviewBytes) + 1);
        }
    }
    if (kind == HttpBodyKind::Image && body.size() <= kMaxPreviewBytes) {
        view.image = QImage::fromData(body);
    }
    view.text = httpExchangeText(entry, bodyText(kind, body, entry.size));
    return view;
}

// 綠色三角形，和 Python 檔的執行標記一樣 / A green triangle, like the run markers of Python files.
void paintMarker(QPainter& painter, const QRect& cell) {
    const qreal size = cell.height() * kTriangleRatio;
    const qreal left = cell.left() + (cell.width() - size) / 2;
    const qreal top = cell.top() + (cell.height() - size) / 2;
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(kRunColour);
    painter.drawPolygon(QPolygonF({QPointF(left, top), QPointF(left + size, top + size / 2), QPointF(left, top + size)}));
}

/// 一個 .http 編輯器的執行標記與 Ctrl+Enter／Alt+Enter；是編輯器的子物件，跟著它一起消失。
/// One .http editor's run markers and Ctrl+Enter / Alt+Enter; a child of the editor, gone along with it.
class HttpGutter : public QObject {
public:
    HttpGutter(CodeEditor* editor, HttpClient* client) : QObject(editor), editor_(editor), client_(client), timer_(new QTimer(this)) {
        setObjectName(QString::fromLatin1(kGutterName));
        timer_->setSingleShot(true);
        timer_->setInterval(kRefreshDelayMs);
        connect(timer_, &QTimer::timeout, this, &HttpGutter::refresh);
        connect(editor_->document(), &QTextDocument::contentsChanged, timer_, qOverload<>(&QTimer::start));
        connect(editor_, &CodeEditor::languageChanged, this, &HttpGutter::refresh);
        connect(editor_, &CodeEditor::fileLoaded, this, &HttpGutter::refresh);
        editor_->addGutterPainter([this](QPainter& painter, int line, const QRect& row) {
            if (shown_ && lines_.contains(line)) {
                paintMarker(painter, QRect(editor_->runColumnLeft(), row.top(), editor_->runColumnWidth(),
                                           editor_->fontMetrics().height()));
            }
        });
        editor_->installEventFilter(this);
        refresh();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        const bool key = event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress;
        if (watched != editor_ || !key || !shown_ || client_ == nullptr || QApplication::activePopupWidget() != nullptr) {
            return QObject::eventFilter(watched, event);
        }
        const auto* press = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers modifiers = press->modifiers() & ~Qt::KeypadModifier;
        const bool enter = press->key() == Qt::Key_Return || press->key() == Qt::Key_Enter;
        const bool run = enter && modifiers == Qt::ControlModifier;
        const bool menu = enter && modifiers == Qt::AltModifier;
        const int line = editor_->textCursor().blockNumber();
        if ((!run && !menu) || httpRequestAtLine(parseHttpFile(editor_->currentText()), line) < 0) {
            return QObject::eventFilter(watched, event);
        }
        // 接下覆寫，按鍵才不會變成視窗的 Show Intention Actions 或編輯器的 Split Line
        // Accept the override so the key is not taken by the window's Show Intention Actions or the editor's Split Line.
        event->accept();
        if (event->type() == QEvent::KeyPress) {
            if (run) {
                client_->runAt(editor_, line);
            } else {
                showMenu(line);
            }
        }
        return true;
    }

private:
    void refresh() {
        const bool active = editor_->languageId() == QLatin1String(kLanguageId) && !editor_->isLargeFile();
        if (active != shown_) {
            shown_ = active;
            editor_->setRunColumnWidth(active ? editor_->fontMetrics().height() : 0);
            if (active) {
                editor_->setRunColumnClickHandler([this](int line, const QPoint&) { return onClick(line); });
            } else {
                editor_->setRunColumnClickHandler({});
            }
        }
        lines_.clear();
        if (active) {
            for (const HttpRequestBlock& request : parseHttpFile(editor_->currentText()).requests) {
                lines_.insert(request.requestLine);
            }
        }
        editor_->gutter()->update();
    }

    bool onClick(int line) {
        if (!shown_ || !lines_.contains(line) || client_ == nullptr) {
            return false;
        }
        client_->runAt(editor_, line);
        return true;
    }

    void showMenu(int line) {
        const HttpFile file = parseHttpFile(editor_->currentText());
        const int index = httpRequestAtLine(file, line);
        if (index < 0) {
            return;
        }
        const QString title = httpRequestTitle(file.requests.at(index)).replace(u'&', QStringLiteral("&&"));
        QMenu menu(editor_);
        menu.addAction(HttpClient::tr("Run '%1'").arg(title), this, [this, line] {
            if (client_ != nullptr) {
                client_->runAt(editor_, line);
            }
        });
        menu.addAction(HttpClient::tr("Run All Requests in File"), this, [this] {
            if (client_ != nullptr) {
                client_->runAll(editor_);
            }
        });
        menu.exec(editor_->viewport()->mapToGlobal(editor_->cursorRect().bottomLeft()));
    }

    CodeEditor* editor_;
    QPointer<HttpClient> client_;
    QTimer* timer_;
    QSet<int> lines_;
    bool shown_ = false;
};

}  // namespace

HttpClient::HttpClient(Hooks hooks, QWidget* bannerParent, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    createBanner(bannerParent);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &HttpClient::styleBanner);
}

HttpClient::~HttpClient() {
    finishTask();
    retireProcess(process_.data(), this);
}

QWidget* HttpClient::banner() const {
    return banner_;
}

void HttpClient::createBanner(QWidget* parent) {
    banner_ = new QFrame(parent);
    banner_->setObjectName(QStringLiteral("httpClientBanner"));
    banner_->setAutoFillBackground(true);
    environments_ = new QComboBox(banner_);
    environments_->setObjectName(QStringLiteral("httpEnvironment"));
    environments_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto* runAllButton = new QToolButton(banner_);
    runAllButton->setText(tr("Run All Requests in File"));
    runAllButton->setAutoRaise(true);
    auto* historyButton = new QToolButton(banner_);
    historyButton->setText(tr("Show HTTP Requests History"));
    historyButton->setAutoRaise(true);
    environmentNote_ = new QLabel(banner_);
    environmentNote_->setTextFormat(Qt::PlainText);
    environmentNote_->setWordWrap(true);
    auto* layout = new QHBoxLayout(banner_);
    layout->setContentsMargins(scaled(kBannerPaddingX), scaled(kBannerPaddingY), scaled(kBannerPaddingX), scaled(kBannerPaddingY));
    layout->addWidget(new QLabel(tr("Environment:"), banner_));
    layout->addWidget(environments_);
    layout->addWidget(runAllButton);
    layout->addWidget(historyButton);
    layout->addWidget(environmentNote_, 1);
    connect(environments_, qOverload<int>(&QComboBox::activated), this, &HttpClient::environmentChosen);
    connect(runAllButton, &QToolButton::clicked, this, [this] { runAll(editor_); });
    connect(historyButton, &QToolButton::clicked, this, &HttpClient::showHistory);
    banner_->hide();
    styleBanner();
}

void HttpClient::styleBanner() {
    const Theme& theme = currentTheme();
    QPalette palette = banner_->palette();
    palette.setColor(QPalette::Window, blend(theme.panelBackground, theme.accent, kBannerTint));
    palette.setColor(QPalette::WindowText, theme.foreground);
    banner_->setPalette(palette);
}

void HttpClient::editorChanged() {
    CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    disconnect(languageConnection_);
    if (editor != nullptr) {
        // 另存成 .http 或改了語言時跟著變 / Follow a Save As to .http or a language change.
        languageConnection_ = connect(editor, &CodeEditor::languageChanged, this, &HttpClient::editorChanged);
    }
    const bool http = editor != nullptr && editor->languageId() == QLatin1String(kLanguageId);
    if (http && editor->findChild<QObject*>(QString::fromLatin1(kGutterName), Qt::FindDirectChildrenOnly) == nullptr) {
        new HttpGutter(editor, this);
    }
    editor_ = http ? editor : nullptr;
    banner_->setVisible(http);
    if (http) {
        loadEnvironments(editor->filePath());
    }
}

void HttpClient::loadEnvironments(const QString& filePath) {
    const int generation = ++environmentGeneration_;
    const QString root = hooks_.projectRoot ? hooks_.projectRoot() : QString();
    auto* watcher = new QFutureWatcher<HttpEnvironments>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, root] {
        watcher->deleteLater();
        if (generation != environmentGeneration_) {
            return;
        }
        const HttpEnvironments environments = watcher->result();
        const QString wanted = openSettings()->value(projectKey(root, QLatin1String(kEnvironmentKey))).toString();
        const QSignalBlocker blocker(environments_);
        environments_->clear();
        environments_->addItem(tr("No Environment"), QString());
        for (const QString& name : environments.names) {
            environments_->addItem(name, name);
        }
        environments_->setCurrentIndex(qMax(0, environments_->findData(wanted)));
        environment_ = environments_->currentData().toString();
        environmentNote_->setText(environments.errors.join(QStringLiteral("; ")));
        emit environmentsLoaded();
    });
    watcher->setFuture(QtConcurrent::run([filePath, root] { return loadHttpEnvironments(filePath, root); }));
}

void HttpClient::environmentChosen(int index) {
    environment_ = environments_->itemData(index).toString();
    const QString root = hooks_.projectRoot ? hooks_.projectRoot() : QString();
    openSettings()->setValue(projectKey(root, QLatin1String(kEnvironmentKey)), environment_);
}

void HttpClient::setEnvironment(const QString& name) {
    const int index = environments_->findData(name);
    if (index >= 0) {
        environments_->setCurrentIndex(index);
    }
    environment_ = name;
}

void HttpClient::runAt(CodeEditor* editor, int line) {
    if (editor == nullptr) {
        return;
    }
    const int index = httpRequestAtLine(parseHttpFile(editor->currentText()), line);
    if (index >= 0) {
        startRun(editor, {index});
    }
}

void HttpClient::runAll(CodeEditor* editor) {
    if (editor == nullptr) {
        return;
    }
    const qsizetype count = parseHttpFile(editor->currentText()).requests.size();
    if (count == 0) {
        if (hooks_.status) {
            hooks_.status(tr("There are no requests in this file."));
        }
        return;
    }
    QList<int> indexes;
    for (int i = 0; i < count; ++i) {
        indexes.append(i);
    }
    startRun(editor, indexes);
}

void HttpClient::startRun(CodeEditor* editor, const QList<int>& indexes) {
    PrepareInput input;
    input.projectRoot = hooks_.projectRoot ? hooks_.projectRoot() : QString();
    // 未存檔的分頁以專案根目錄為基準解析相對路徑 / An unsaved tab resolves relative paths against the project root.
    input.filePath = editor->filePath().isEmpty() ? QDir(input.projectRoot).filePath(QStringLiteral("untitled.http"))
                                                  : editor->filePath();
    input.text = editor->currentText();
    input.indexes = indexes;
    input.environment = environment_;
    input.findCurl = !curlResolved_;
    if (input.projectRoot != handlerProject_) {
        handlerVariables_.clear();
        handlerProject_ = input.projectRoot;
    }
    const int generation = runGeneration_;
    auto* watcher = new QFutureWatcher<PrepareOutput>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, filePath = input.filePath, root = input.projectRoot] {
        watcher->deleteLater();
        if (generation != runGeneration_) {
            return;  // 準備期間按了取消 / Cancelled while preparing.
        }
        const PrepareOutput output = watcher->result();
        if (!curlResolved_) {
            curl_ = output.curl;
            curlResolved_ = true;
        }
        for (const HttpRequestBlock& block : output.requests) {
            queue_.append({block, output.variables, filePath, root});
        }
        startNext();
    });
    watcher->setFuture(QtConcurrent::run([input = std::move(input)] { return prepareRequests(input); }));
}

void HttpClient::startNext() {
    if (process_ != nullptr || completing_ || preparing_) {
        return;
    }
    if (queue_.isEmpty()) {
        if (panel_ != nullptr) {
            panel_->setRunning(QString());
        }
        return;
    }
    Queued next = queue_.takeFirst();
    if (next.projectRoot == handlerProject_) {
        next.variables.insert(handlerVariables_);
    }
    preparing_ = true;
    const int generation = runGeneration_;
    auto* watcher = new QFutureWatcher<PreparedHttpRequest>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, root = next.projectRoot] {
        watcher->deleteLater();
        preparing_ = false;
        if (generation == runGeneration_) {
            send(watcher->result(), root);
        } else {
            startNext();  // 取消之後又開始的執行在等 / A run started after the cancellation is waiting.
        }
    });
    watcher->setFuture(QtConcurrent::run([next = std::move(next)] {
        return prepareHttpRequest(next.block, next.variables, next.filePath, next.projectRoot);
    }));
}

void HttpClient::send(PreparedHttpRequest request, const QString& projectRoot) {
    if (request.error.isEmpty() && curl_.isEmpty()) {
        request.error = tr("curl was not found, so the request cannot be sent.");
    }
    running_ = Running{};
    running_.request = request;
    running_.projectRoot = projectRoot;
    running_.time = QDateTime::currentDateTime();
    running_.elapsed.start();
    if (!request.error.isEmpty()) {
        completeExchange(0, false);
        return;
    }
    startProcess(request);
}

void HttpClient::startProcess(const PreparedHttpRequest& request) {
    running_.arguments = httpCurlArguments(request);
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(curl_);
    process->setArguments(running_.arguments);
    connect(process, &QProcess::readyReadStandardOutput, this, &HttpClient::readOutput);
    connect(process, &QProcess::readyReadStandardError, this, [this, process] {
        const QByteArray chunk = process->readAllStandardError();
        running_.errors += chunk.left(qMax<qsizetype>(0, kMaxErrorBytes - running_.errors.size()));
    });
    connect(process, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) { processFinished(exitCode, status == QProcess::CrashExit); });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            running_.errors = tr("curl could not be started.").toUtf8();
            processFinished(-1, true);
        }
    });
    task_ = BackgroundTasks::instance().start(this, tr("Running HTTP request…"), [this] { cancel(); });
    process->start();
    // 本文只經標準輸入給 curl（--data-binary @-），不上命令列 / The body reaches curl only on standard input.
    if (request.hasBody) {
        process->write(request.body);
    }
    process->closeWriteChannel();
    if (HttpClientPanel* view = panel()) {
        view->setRunning(tr("Running %1").arg(request.title));
    }
}

void HttpClient::readOutput() {
    QProcess* process = process_;
    if (process == nullptr || running_.truncated) {
        return;
    }
    running_.output += process->readAllStandardOutput();
    if (running_.output.size() > kHttpMaxBodyBytes + kHeaderAllowance) {
        running_.output.truncate(kHttpMaxBodyBytes + kHeaderAllowance);
        running_.truncated = true;
        process->kill();
    }
}

void HttpClient::processFinished(int exitCode, bool crashed) {
    QProcess* process = process_;
    if (process == nullptr) {
        return;
    }
    readOutput();
    process_ = nullptr;
    retireProcess(process, this);
    finishTask();
    completeExchange(exitCode, crashed);
}

void HttpClient::completeExchange(int exitCode, bool crashed) {
    completing_ = true;
    ExchangeInput input;
    input.request = running_.request;
    input.arguments = running_.arguments;
    input.output = std::exchange(running_.output, {});
    input.errors = running_.errors;
    input.time = running_.time;
    input.durationMs = running_.elapsed.isValid() ? running_.elapsed.elapsed() : 0;
    input.exitCode = exitCode;
    input.crashed = crashed && !running_.truncated;
    input.truncated = running_.truncated;
    input.directory = historyDirectory();
    auto* watcher = new QFutureWatcher<ExchangeView>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, project = running_.projectRoot] {
        watcher->deleteLater();
        completing_ = false;
        const ExchangeView view = watcher->result();
        if (project == handlerProject_) {
            applyHttpHandlerChanges(view.changes, &handlerVariables_);
        }
        showExchange(view.entry, view.text, view.image);
        emit exchangeFinished();
        startNext();
    });
    watcher->setFuture(QtConcurrent::run([input = std::move(input)] { return completeExchangeWork(input); }));
}

void HttpClient::showExchange(const HttpHistoryEntry& entry, const QString& text, const QImage& image) {
    HttpClientPanel* view = panel();
    if (view == nullptr) {
        return;
    }
    // 紀錄還沒讀進來時重讀一次，剛存好的這筆也在裡面 / Before the history has loaded, read it again; it includes this one.
    if (historyLoaded_) {
        view->prependEntry(entry, text, image);
    } else {
        loadHistory();
    }
}

HttpClientPanel* HttpClient::panel() {
    HttpClientPanel* view = hooks_.showPanel ? hooks_.showPanel() : nullptr;
    if (view != nullptr && view != panel_) {
        panel_ = view;
        connect(view, &HttpClientPanel::cancelRequested, this, &HttpClient::cancel);
        connect(view, &HttpClientPanel::entrySelected, this, &HttpClient::loadEntry);
        connect(view, &HttpClientPanel::openRequested, this, [this](const QString& name) {
            if (hooks_.openFile) {
                hooks_.openFile(QDir(historyDirectory()).filePath(name));
            }
        });
        loadHistory();
    }
    return view;
}

void HttpClient::showHistory() {
    if (panel() != nullptr) {
        loadHistory();
    }
}

void HttpClient::loadHistory() {
    const int generation = ++historyGeneration_;
    historyLoaded_ = false;
    auto* watcher = new QFutureWatcher<QList<HttpHistoryEntry>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != historyGeneration_ || panel_ == nullptr) {
            return;
        }
        historyLoaded_ = true;
        panel_->setEntries(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([directory = historyDirectory()] { return readHttpHistory(directory); }));
}

void HttpClient::loadEntry(const HttpHistoryEntry& entry) {
    auto* watcher = new QFutureWatcher<ExchangeView>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const ExchangeView view = watcher->result();
        if (panel_ != nullptr) {
            panel_->showEntry(view.entry, view.text, view.image);
        }
    });
    watcher->setFuture(QtConcurrent::run([directory = historyDirectory(), entry] { return loadEntryWork(directory, entry); }));
}

void HttpClient::cancel() {
    ++runGeneration_;
    queue_.clear();
    if (QProcess* process = process_) {
        process_ = nullptr;
        retireProcess(process, this);
    }
    finishTask();
    if (panel_ != nullptr && !completing_) {
        panel_->setRunning(QString());
    }
}

void HttpClient::finishTask() {
    if (task_ != 0) {
        BackgroundTasks::instance().finish(std::exchange(task_, BackgroundTasks::Id{0}));
    }
}

void HttpClient::setCurlProgram(const QString& program) {
    curl_ = program;
    curlResolved_ = !program.isEmpty();
}

QString HttpClient::historyDirectory() const {
    return httpHistoryDirectory(configDirectory(), hooks_.projectRoot ? hooks_.projectRoot() : QString());
}

bool HttpClient::isRunning() const {
    return process_ != nullptr || completing_ || preparing_ || !queue_.isEmpty();
}

}  // namespace je
