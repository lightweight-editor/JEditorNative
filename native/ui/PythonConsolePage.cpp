#include "ui/PythonConsolePage.h"

#include "core/Settings.h"
#include "ui/ConsoleVariablesPanel.h"
#include "ui/DataViewPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QSaveFile>
#include <QSplitter>
#include <QTemporaryDir>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// PyCharm 把這兩個選項放在 Console 設定；這裡放在主控台自己的工具列，全域保存。
// PyCharm keeps both options in its Console settings; here they sit on the console's own toolbar and are
// saved globally.
constexpr char kShowVariablesKey[] = "console/showVariables";
constexpr char kUseIPythonKey[] = "console/useIPython";
constexpr char kChannelTemplate[] = "jeditor-console-XXXXXX";
constexpr int kTerminalWidth = 600;
constexpr int kVariablesWidth = 280;

bool writeFile(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

/// 一輪讀到的東西：變數摘要與展開回覆，加上資料檢視的回覆 / One round of reading: snapshots and expansions,
/// plus Data View answers.
struct ChannelRead {
    ConsoleChannelUpdate update;
    QList<DataWindow> data;
};

}  // namespace

PythonConsolePage::PythonConsolePage(QWidget* parent)
    : QWidget(parent),
      terminal_(new TerminalWidget(this)),
      variables_(new ConsoleVariablesPanel(this)),
      watcher_(new QFileSystemWatcher(this)) {
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(terminal_);
    splitter->addWidget(variables_);
    splitter->setStretchFactor(0, 1);
    // 兩邊的寬度跟著介面字型縮放 / Both widths follow the UI font.
    splitter->setSizes({scaled(kTerminalWidth), scaled(kVariablesWidth)});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createToolBar());
    layout->addWidget(splitter, 1);
    setFocusProxy(terminal_);
    variables_->setRequester([this](const ConsoleVariablePath& path) { return sendRequest(path); });
    variables_->setSetter([this](const ConsoleVariablePath& path, const QString& value) { return sendSetRequest(path, value); });
    connect(variables_, &ConsoleVariablesPanel::valueRejected, this,
            [this](const QString& error) { QMessageBox::warning(this, tr("Set Value"), error); });
    variables_->setVisible(showVariables_->isChecked());
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, &PythonConsolePage::readChannel);
    connect(terminal_, &TerminalWidget::finished, this, [this] {
        variables_->clear();
        failPendingData(tr("The Python Console has ended"));
    });
    connect(variables_, &ConsoleVariablesPanel::viewDataRequested, this, &PythonConsolePage::openDataView);
}

PythonConsolePage::~PythonConsolePage() {
    // 先結束直譯器再刪通道資料夾，橋接才不會寫進正在刪的資料夾
    // End the interpreter before its channel folder is removed, so the bridge never writes into a folder being deleted.
    delete terminal_;
    terminal_ = nullptr;
    channel_.reset();
}

QWidget* PythonConsolePage::createToolBar() {
    auto* bar = new QToolBar(this);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    bar->setContentsMargins(toolBarMargins());
    const std::unique_ptr<QSettings> settings = openSettings();
    showVariables_ = bar->addAction(tr("Show Variables"));
    showVariables_->setObjectName(QStringLiteral("showConsoleVariables"));
    showVariables_->setCheckable(true);
    showVariables_->setChecked(settings->value(QLatin1String(kShowVariablesKey), true).toBool());
    showVariables_->setToolTip(tr("Show the console's variables beside it"));
    connect(showVariables_, &QAction::toggled, this, [this](bool shown) {
        openSettings()->setValue(QLatin1String(kShowVariablesKey), shown);
        setVariablesShown(shown);
    });
    // 和 PyCharm 一樣預設開啟：專案直譯器裝了 IPython 就用它 / On by default as in PyCharm: IPython is used when
    // the project interpreter has it.
    useIPython_ = bar->addAction(tr("Use IPython if available"));
    useIPython_->setObjectName(QStringLiteral("useIPython"));
    useIPython_->setCheckable(true);
    useIPython_->setChecked(settings->value(QLatin1String(kUseIPythonKey), true).toBool());
    useIPython_->setToolTip(tr("Takes effect the next time a Python Console starts"));
    connect(useIPython_, &QAction::toggled, this, [](bool use) { openSettings()->setValue(QLatin1String(kUseIPythonKey), use); });
    return bar;
}

void PythonConsolePage::start(const QString& interpreter, const QString& workingDirectory, const QProcessEnvironment& environment) {
    if (!prepareChannel()) {
        terminal_->start(QStringList{interpreter, QStringLiteral("-i")}, workingDirectory, environment);
        return;
    }
    const QString folder = channel_->path();
    watcher_->addPath(folder);
    const QString bridge = QDir::toNativeSeparators(QDir(folder).filePath(QLatin1String(console_channel::kBridgeFile)));
    terminal_->start(consoleCommand(interpreter, bridge), workingDirectory,
                     consoleEnvironment(environment, QDir::toNativeSeparators(folder), useIPython_->isChecked()));
}

void PythonConsolePage::setVariablesShown(bool shown) {
    if (showVariables_->isChecked() != shown) {
        // 經由動作的 toggled 再回到這裡，設定也一併保存 / Comes back here through the action's toggled signal,
        // which also saves the setting.
        showVariables_->setChecked(shown);
        return;
    }
    variables_->setVisible(shown);
    writeEnabledFlag(shown);
    if (shown) {
        sendRequest({});
    } else {
        variables_->clear();
    }
}

bool PythonConsolePage::variablesShown() const {
    return showVariables_->isChecked();
}

QString PythonConsolePage::channelFolder() const {
    return channel_ ? channel_->path() : QString();
}

bool PythonConsolePage::prepareChannel() {
    if (channel_) {
        return true;
    }
    // 橋接只有幾十 KB，寫進本機暫存資料夾；直譯器啟動前它一定要在，所以不能等工作執行緒。
    // The bridge is a few tens of KB written to the local temp folder; it must exist before the interpreter
    // starts, so this cannot wait for a worker thread.
    const QByteArray script = consoleBridgeScript();
    auto channel = std::make_unique<QTemporaryDir>(QDir::temp().filePath(QLatin1String(kChannelTemplate)));
    if (script.isEmpty() || !channel->isValid()
        || !writeFile(QDir(channel->path()).filePath(QLatin1String(console_channel::kBridgeFile)), script)) {
        return false;
    }
    channel_ = std::move(channel);
    writeEnabledFlag(showVariables_->isChecked());
    return true;
}

void PythonConsolePage::writeEnabledFlag(bool enabled) {
    if (!channel_) {
        return;
    }
    const QString path = QDir(channel_->path()).filePath(QLatin1String(console_channel::kEnabledFile));
    if (enabled) {
        writeFile(path, QByteArray());
    } else {
        QFile::remove(path);
    }
}

qint64 PythonConsolePage::sendRequest(const ConsoleVariablePath& path) {
    if (!channel_ || terminal_ == nullptr || !terminal_->isRunning()) {
        return -1;
    }
    const qint64 id = nextRequest_++;
    const QString file = QDir(channel_->path()).filePath(consoleRequestFileName(id));
    return writeFile(file, consoleChildrenRequest(id, path)) ? id : -1;
}

qint64 PythonConsolePage::sendSetRequest(const ConsoleVariablePath& path, const QString& value) {
    if (!channel_ || terminal_ == nullptr || !terminal_->isRunning()) {
        return -1;
    }
    const qint64 id = nextRequest_++;
    const QString file = QDir(channel_->path()).filePath(consoleRequestFileName(id));
    return writeFile(file, consoleSetRequest(id, path, value)) ? id : -1;
}

void PythonConsolePage::readChannel() {
    if (!channel_) {
        return;
    }
    // 一次只讀一輪；讀的時候又有變化就在讀完後再讀 / One read at a time; a change during a read triggers
    // another read once it is done.
    if (reading_) {
        readAgain_ = true;
        return;
    }
    reading_ = true;
    auto* watcher = new QFutureWatcher<ChannelRead>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        reading_ = false;
        const ChannelRead read = watcher->result();
        applyUpdate(read.update);
        applyData(read.data);
        if (std::exchange(readAgain_, false)) {
            readChannel();
        }
    });
    const QString folder = channel_->path();
    const qint64 lastSequence = lastSequence_;
    watcher->setFuture(QtConcurrent::run([folder, lastSequence] {
        return ChannelRead{readConsoleChannel(folder, lastSequence), readDataAnswers(folder)};
    }));
}

void PythonConsolePage::applyUpdate(const ConsoleChannelUpdate& update) {
    if (update.snapshot) {
        lastSequence_ = std::max(lastSequence_, update.snapshot->sequence);
        if (variablesShown()) {
            variables_->showSnapshot(*update.snapshot);
        }
    }
    for (const ConsoleChildren& children : update.children) {
        variables_->showChildren(children);
    }
    if (update.snapshot) {
        emit snapshotArrived();
    }
}

void PythonConsolePage::openDataView(const ConsoleVariablePath& path, const QString& title) {
    const QPointer<PythonConsolePage> page(this);
    DataViewPage::Source source;
    source.title = title;
    source.owner = this;
    source.columnLimit = data_view::kConsoleColumns;
    source.fetch = [page, path](const DataRequest& request, QObject* context, DataViewPage::Handler handler) {
        if (page == nullptr) {
            handler(dataErrorWindow(tr("The Python Console has ended")));
            return;
        }
        page->requestData(path, request, context, std::move(handler));
    };
    DataViewPage* view = DataViewPanel::forWindow(this)->open(source);
    // 和 PyCharm 一樣，每個敘述跑完都更新 / As in PyCharm, the view updates after every statement.
    view->addSourceConnection(connect(this, &PythonConsolePage::snapshotArrived, view, &DataViewPage::reload));
}

void PythonConsolePage::requestData(const ConsoleVariablePath& path, const DataRequest& request, QObject* context,
                                    std::function<void(const DataWindow&)> handler) {
    if (!channel_ || terminal_ == nullptr || !terminal_->isRunning()) {
        handler(dataErrorWindow(tr("The Python Console is not running")));
        return;
    }
    const qint64 id = nextRequest_++;
    const QString file = QDir(channel_->path()).filePath(consoleRequestFileName(id));
    if (!writeFile(file, consoleDataRequest(id, path, request))) {
        handler(dataErrorWindow(tr("Could not ask the Python Console for the data")));
        return;
    }
    dataPending_.insert(id, PendingData{QPointer<QObject>(context), std::move(handler)});
}

void PythonConsolePage::applyData(const QList<DataWindow>& answers) {
    for (const DataWindow& window : answers) {
        const PendingData pending = dataPending_.take(window.id);
        if (pending.context != nullptr && pending.handler) {
            pending.handler(window);
        }
    }
}

void PythonConsolePage::failPendingData(const QString& message) {
    const QHash<qint64, PendingData> pending = std::exchange(dataPending_, {});
    for (const PendingData& entry : pending) {
        if (entry.context != nullptr && entry.handler) {
            entry.handler(dataErrorWindow(message));
        }
    }
}

}  // namespace je
