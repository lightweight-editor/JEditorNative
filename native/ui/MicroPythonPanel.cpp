#include "ui/MicroPythonPanel.h"

#include "core/ProcessCleanup.h"
#include "core/Settings.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QSplitter>
#include <QStyle>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kListTimeoutMs = 30000;
constexpr int kCheckTimeoutMs = 30000;
constexpr int kFileTimeoutMs = 120000;
constexpr int kResetTimeoutMs = 30000;
// 一批最多兩百個檔案，慢的板子每個檔案要好幾秒 / A batch holds up to 200 files and a slow board takes seconds per file.
constexpr int kUploadTimeoutMs = 15 * 60 * 1000;
constexpr qsizetype kMaxCollectedChars = 1024 * 1024;
constexpr int kMaxOutputBlocks = 5000;
constexpr int kPortChars = 24;
constexpr int kFilesPaneWidth = 220;
constexpr int kOutputPaneWidth = 420;
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kDirectoryRole = Qt::UserRole + 2;
constexpr int kLoadedRole = Qt::UserRole + 3;
constexpr char kPortKey[] = "microPython/port";
constexpr char kDefaultFileName[] = "main.py";
enum Column { kNameColumn, kSizeColumn };

QToolBar* toolBar(QWidget* parent) {
    auto* bar = new QToolBar(parent);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    bar->setContentsMargins(toolBarMargins());
    return bar;
}

QMessageBox* question(QWidget* parent, const QString& title, const QString& text) {
    auto* box = new QMessageBox(QMessageBox::Question, title, text, QMessageBox::Yes | QMessageBox::No, parent);
    box->setDefaultButton(QMessageBox::No);
    box->setAttribute(Qt::WA_DeleteOnClose);
    return box;
}

}  // namespace

MicroPythonPanel::MicroPythonPanel(std::function<QString()> python, std::function<Context()> context, QStringList command,
                                   QWidget* parent)
    : QWidget(parent), python_(std::move(python)), context_(std::move(context)), mpremote_(std::move(command)),
      fixedCommand_(!mpremote_.isEmpty()), devices_(new QComboBox(this)), output_(new QPlainTextEdit(this)) {
    output_->setObjectName(QStringLiteral("microPythonOutput"));
    output_->setReadOnly(true);
    output_->setMaximumBlockCount(kMaxOutputBlocks);
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(createFilesPane());
    splitter->addWidget(output_);
    splitter->setStretchFactor(1, 1);
    // 兩邊的寬度跟著介面字型縮放 / Both widths follow the UI font.
    splitter->setSizes({scaled(kFilesPaneWidth), scaled(kOutputPaneWidth)});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createDeviceBar());
    layout->addWidget(splitter, 1);
    updateButtons();
}

MicroPythonPanel::~MicroPythonPanel() {
    // 還在跑的子程序交給事件迴圈回收，介面執行緒不等它 / A running child is reaped by the event loop; the UI thread never waits.
    retireProcess(process_, this);
    retireProcess(stopping_, this);
}

QWidget* MicroPythonPanel::createDeviceBar() {
    // 工具列放不下時自動收進 » 選單，窄的工具視窗也用得到每個按鈕
    // A toolbar folds what does not fit into its » menu, so a narrow tool window still reaches every button.
    QToolBar* bar = toolBar(this);
    devices_->setObjectName(QStringLiteral("microPythonDevices"));
    devices_->setEditable(true);
    devices_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    devices_->setMinimumContentsLength(kPortChars);
    devices_->addItem(tr("Auto-detect"), QString::fromLatin1(kMicroPythonAutoPort));
    devices_->setToolTip(tr("The board's serial port; pick one or type a device such as COM5 or /dev/ttyACM0"));
    refresh_ = bar->addAction(tr("Refresh"), this, &MicroPythonPanel::refreshDevices);
    bar->addWidget(devices_);
    run_ = bar->addAction(tr("Run"), this, &MicroPythonPanel::runCurrentFile);
    upload_ = bar->addAction(tr("Upload File"), this, &MicroPythonPanel::uploadCurrentFile);
    uploadProject_ = bar->addAction(tr("Upload Project"), this, &MicroPythonPanel::uploadProject);
    stop_ = bar->addAction(tr("Stop"), this, &MicroPythonPanel::stop);
    reset_ = bar->addAction(tr("Reset"), this, &MicroPythonPanel::resetBoard);
    repl_ = bar->addAction(tr("REPL"), this, &MicroPythonPanel::openRepl);
    connect(devices_, &QComboBox::activated, this, [this](int index) {
        openSettings()->setValue(QLatin1String(kPortKey), devices_->itemData(index));
    });
    return bar;
}

QWidget* MicroPythonPanel::createFilesPane() {
    auto* pane = new QWidget(this);
    QToolBar* bar = toolBar(pane);
    refreshFiles_ = bar->addAction(tr("Refresh Files"), this, &MicroPythonPanel::refreshFiles);
    download_ = bar->addAction(tr("Download…"), this, &MicroPythonPanel::downloadSelected);
    remove_ = bar->addAction(tr("Delete"), this, &MicroPythonPanel::removeSelected);
    files_ = new QTreeWidget(pane);
    files_->setObjectName(QStringLiteral("microPythonFiles"));
    files_->setHeaderLabels({tr("Board Files"), tr("Size")});
    files_->setUniformRowHeights(true);
    files_->header()->setStretchLastSection(false);
    files_->header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
    files_->header()->setSectionResizeMode(kSizeColumn, QHeaderView::ResizeToContents);
    connect(files_, &QTreeWidget::itemExpanded, this, &MicroPythonPanel::onItemExpanded);
    connect(files_, &QTreeWidget::currentItemChanged, this, &MicroPythonPanel::updateButtons);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(bar);
    layout->addWidget(files_, 1);
    return pane;
}

void MicroPythonPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!std::exchange(shownOnce_, true)) {
        refreshDevices();
    }
}

QString MicroPythonPanel::port() const {
    const QString text = devices_->currentText().trimmed();
    if (const int index = devices_->findText(text); index >= 0) {
        return devices_->itemData(index).toString();
    }
    return text.isEmpty() ? QString::fromLatin1(kMicroPythonAutoPort) : text;
}

bool MicroPythonPanel::busy() const {
    return process_ != nullptr || stopping_ != nullptr;
}

bool MicroPythonPanel::ready() {
    if (busy()) {
        emit message(tr("MicroPython is busy. Wait for it or press Stop."));
        return false;
    }
    return true;
}

bool MicroPythonPanel::checkPort(const QStringList& arguments) {
    if (arguments.isEmpty()) {
        emit message(tr("The device name or path is not valid"));
        return false;
    }
    return true;
}

void MicroPythonPanel::withMpremote(std::function<void()> next) {
    if (!ready()) {
        return;
    }
    if (fixedCommand_) {
        next();
        return;
    }
    const QString python = python_ ? python_() : QString();
    if (python.isEmpty()) {
        emit pythonMissing();
        return;
    }
    if (python == checkedPython_) {
        next();
        return;
    }
    checkMpremote(python, std::move(next));
}

void MicroPythonPanel::checkMpremote(const QString& python, std::function<void()> next) {
    // 只檢查能不能匯入，不連板子 / Only checks the import; no board is touched.
    const QStringList command{python, QStringLiteral("-c"), QStringLiteral("import mpremote")};
    start({.command = command, .timeoutMs = kCheckTimeoutMs, .done = [this, python, next = std::move(next)](bool ok, const QString&) {
        if (!ok) {
            offerInstall(python);
            return;
        }
        checkedPython_ = python;
        mpremote_ = {python, QStringLiteral("-m"), QStringLiteral("mpremote")};
        next();
    }});
}

void MicroPythonPanel::offerInstall(const QString& python) {
    QMessageBox* box = question(this, tr("MicroPython"),
                                tr("MicroPython boards are reached through the mpremote package, which is not installed for\n%1\n\n"
                                   "Install it now?")
                                    .arg(QDir::toNativeSeparators(python)));
    connect(box, &QMessageBox::finished, this, [this, python](int result) {
        if (result == QMessageBox::Yes) {
            emit installRequested(python);
        }
    });
    box->open();
}

void MicroPythonPanel::start(Job job) {
    if (job.command.isEmpty()) {
        return;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(job.command.first());
    process->setArguments(job.command.mid(1));
    process->setWorkingDirectory(QDir::homePath());
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // 輸出一律 UTF-8 且不緩衝，板子上的程式印的字才會即時出現
    // Output is always UTF-8 and unbuffered, so what the board's program prints appears at once.
    environment.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    environment.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);
    done_ = std::move(job.done);
    stream_ = job.stream;
    interruptOnStop_ = job.interruptOnStop;
    failed_ = false;
    collected_.clear();
    decoder_ = QStringDecoder(QStringDecoder::Utf8);
    ansi_.reset();
    connect(process, &QProcess::readyReadStandardOutput, this, &MicroPythonPanel::onOutput);
    connect(process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) { finishJob(status == QProcess::NormalExit && code == 0); });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finishJob(false);
        }
    });
    if (job.timeoutMs > 0) {
        // 計時器屬於程序、連線屬於面板：兩者任一消失，逾時都不會再觸發
        // The timer belongs to the process and the connection to the panel: if either goes, the timeout never fires.
        auto* timer = new QTimer(process);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, process] {
            if (process_ == process) {
                failed_ = true;
                appendOutput(tr("mpremote did not finish in time.") + u'\n');
                process->kill();
            }
        });
        timer->start(job.timeoutMs);
    }
    process->start();
    updateButtons();
}

void MicroPythonPanel::runMpremote(const QStringList& arguments, bool stream, int timeoutMs, Done done) {
    start({.command = mpremote_ + arguments, .stream = stream, .timeoutMs = timeoutMs, .done = std::move(done)});
}

void MicroPythonPanel::onOutput() {
    if (process_ == nullptr) {
        return;
    }
    const QString text = decoder_(process_->readAllStandardOutput());
    if (stream_) {
        appendOutput(text);
        return;
    }
    collected_ += text;
    if (collected_.size() > kMaxCollectedChars) {
        failed_ = true;
        process_->kill();
    }
}

void MicroPythonPanel::finishJob(bool ok) {
    QProcess* process = process_;
    if (process == nullptr) {
        return;
    }
    onOutput();
    process->disconnect(this);
    process->deleteLater();
    process_ = nullptr;
    const Done done = std::exchange(done_, {});
    const QString output = std::exchange(collected_, {});
    const bool succeeded = ok && !failed_;
    updateButtons();
    if (done) {
        done(succeeded, output);
    }
}

void MicroPythonPanel::stop() {
    QProcess* process = process_;
    if (process == nullptr) {
        return;
    }
    const bool interrupt = interruptOnStop_;
    process->disconnect(this);
    process_ = nullptr;
    done_ = {};
    uploadBatches_.clear();
    stopping_ = process;
    // 被終止的 mpremote 結束前仍占著序列埠，所以等它結束才軟重設
    // A killed mpremote holds the serial port until it exits, so the soft reset waits for that.
    const auto ended = [this, process, interrupt] {
        if (stopping_ != process) {
            return;
        }
        stopping_ = nullptr;
        process->deleteLater();
        updateButtons();
        if (interrupt) {
            softReset();
        }
    };
    connect(process, &QProcess::finished, this, ended);
    connect(process, &QProcess::errorOccurred, this, [ended](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            ended();
        }
    });
    if (process->state() == QProcess::Starting) {
        connect(process, &QProcess::started, process, &QProcess::kill);
    }
    appendOutput(tr("Stopped.") + u'\n');
    process->kill();
    updateButtons();
}

void MicroPythonPanel::softReset() {
    const QStringList arguments = mpremoteResetArguments(port(), true);
    if (arguments.isEmpty() || mpremote_.isEmpty() || busy()) {
        return;
    }
    runMpremote(arguments, true, kResetTimeoutMs, {});
}

void MicroPythonPanel::resetBoard() {
    const QStringList arguments = mpremoteResetArguments(port(), false);
    if (!checkPort(arguments)) {
        return;
    }
    withMpremote([this, arguments] {
        runMpremote(arguments, true, kResetTimeoutMs, [this](bool ok, const QString&) {
            emit message(ok ? tr("The board was reset") : tr("The board could not be reset"));
        });
    });
}

void MicroPythonPanel::openRepl() {
    const QStringList arguments = mpremoteReplArguments(port());
    if (!checkPort(arguments)) {
        return;
    }
    withMpremote([this, arguments] { emit replRequested(mpremote_ + arguments, tr("MicroPython REPL")); });
}

void MicroPythonPanel::refreshDevices() {
    withMpremote([this] {
        runMpremote(mpremoteDevicesArguments(), false, kListTimeoutMs, [this](bool ok, const QString& output) {
            if (!ok) {
                appendOutput(output);
                emit message(tr("mpremote could not list the serial ports"));
                return;
            }
            showDevices(parseMicroPythonDevices(output));
        });
    });
}

void MicroPythonPanel::showDevices(const QList<MicroPythonDevice>& devices) {
    const QString current = port();
    const QString chosen = current != QLatin1String(kMicroPythonAutoPort)
                               ? current
                               : openSettings()->value(QLatin1String(kPortKey)).toString();
    devices_->clear();
    devices_->addItem(tr("Auto-detect"), QString::fromLatin1(kMicroPythonAutoPort));
    int firstBoard = -1;
    for (const MicroPythonDevice& device : devices) {
        devices_->addItem(device.label(), device.port);
        if (device.likelyBoard && firstBoard < 0) {
            firstBoard = devices_->count() - 1;
        }
    }
    // 原本選的或上次用的優先，其次第一個像開發板的 / The current or last used port first, then the first likely board.
    int index = chosen.isEmpty() ? -1 : devices_->findData(chosen);
    if (index < 0) {
        index = firstBoard >= 0 ? firstBoard : 0;
    }
    devices_->setCurrentIndex(index);
    emit message(tr("Found %n serial port(s)", nullptr, static_cast<int>(devices.size())));
    if (firstBoard >= 0 && files_->topLevelItemCount() == 0) {
        loadDirectory({});
    }
}

void MicroPythonPanel::refreshFiles() {
    withMpremote([this] { loadDirectory({}); });
}

void MicroPythonPanel::loadDirectory(const QString& directory) {
    const QStringList arguments = mpremoteListArguments(port(), directory);
    if (!checkPort(arguments) || busy()) {
        return;
    }
    runMpremote(arguments, false, kListTimeoutMs, [this, directory](bool ok, const QString& output) {
        if (ok) {
            fillDirectory(directory, parseMicroPythonListing(output));
            return;
        }
        appendOutput(output);
        emit message(tr("Could not list the files on the board"));
        if (QTreeWidgetItem* item = itemForPath(directory); item != nullptr && item != files_->invisibleRootItem()) {
            item->setExpanded(false);
        }
    });
}

QTreeWidgetItem* MicroPythonPanel::itemForPath(const QString& path) const {
    if (path.isEmpty()) {
        return files_->invisibleRootItem();
    }
    for (QTreeWidgetItemIterator it(files_); *it != nullptr; ++it) {
        if ((*it)->data(kNameColumn, kPathRole).toString() == path) {
            return *it;
        }
    }
    return nullptr;
}

void MicroPythonPanel::fillDirectory(const QString& directory, const QList<MicroPythonEntry>& entries) {
    QTreeWidgetItem* parent = itemForPath(directory);
    if (parent == nullptr) {
        return;
    }
    qDeleteAll(parent->takeChildren());
    const QLocale locale;
    for (const MicroPythonEntry& entry : entries) {
        auto* item = new QTreeWidgetItem(parent, {entry.name, entry.directory ? QString() : locale.formattedDataSize(entry.size)});
        item->setData(kNameColumn, kPathRole, joinRemotePath(directory, entry.name));
        item->setData(kNameColumn, kDirectoryRole, entry.directory);
        item->setIcon(kNameColumn, style()->standardIcon(entry.directory ? QStyle::SP_DirIcon : QStyle::SP_FileIcon));
        if (entry.directory) {
            // 資料夾展開時才向板子要內容 / A folder's contents are asked of the board only when it is expanded.
            item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        }
    }
    if (parent != files_->invisibleRootItem()) {
        parent->setData(kNameColumn, kLoadedRole, true);
    }
    updateButtons();
}

void MicroPythonPanel::onItemExpanded(QTreeWidgetItem* item) {
    if (!item->data(kNameColumn, kDirectoryRole).toBool() || item->data(kNameColumn, kLoadedRole).toBool()) {
        return;
    }
    if (busy()) {
        item->setExpanded(false);
        ready();
        return;
    }
    const QString path = item->data(kNameColumn, kPathRole).toString();
    withMpremote([this, path] { loadDirectory(path); });
}

QString MicroPythonPanel::writeTemporary(const Context& context) {
    if (context.filePath.isEmpty() && context.text.isEmpty()) {
        emit message(tr("Open a Python file first"));
        return {};
    }
    // 保留檔名，板子上的 traceback 才看得出是哪個檔案 / The file name is kept so tracebacks on the board name it.
    QString name = QFileInfo(context.filePath).fileName();
    if (const std::optional<QString> remote = normalizedRemotePath(name); !remote || remote->isEmpty()) {
        name = QString::fromLatin1(kDefaultFileName);
    }
    if (!temporary_) {
        temporary_ = std::make_unique<QTemporaryDir>();
    }
    if (temporary_->isValid()) {
        QSaveFile file(QDir(temporary_->path()).filePath(name));
        if (file.open(QIODevice::WriteOnly) && file.write(context.text.toUtf8()) >= 0 && file.commit()) {
            return file.fileName();
        }
    }
    emit message(tr("Could not write a temporary copy of %1").arg(name));
    return {};
}

void MicroPythonPanel::runCurrentFile() {
    // 先確定沒有程序在讀暫存檔，才覆寫它 / The temporary file is overwritten only when no process is reading it.
    if (!ready()) {
        return;
    }
    const QString local = writeTemporary(context_ ? context_() : Context{});
    const QStringList arguments = mpremoteRunArguments(port(), local);
    if (local.isEmpty() || !checkPort(arguments)) {
        return;
    }
    withMpremote([this, arguments, name = QFileInfo(local).fileName()] {
        appendOutput(tr("Running %1 on %2…").arg(name, port()) + u'\n');
        // 板子上的程式可能一直跑（例如閃 LED），所以不設逾時，由 Stop 結束
        // A program on the board may run forever (blinking an LED, say), so there is no timeout; Stop ends it.
        start({.command = mpremote_ + arguments, .stream = true, .interruptOnStop = true, .done = [this, name](bool ok, const QString&) {
            emit message(ok ? tr("%1 finished on the board").arg(name) : tr("%1 failed on the board").arg(name));
        }});
    });
}

void MicroPythonPanel::uploadCurrentFile() {
    if (!ready()) {
        return;
    }
    const QString local = writeTemporary(context_ ? context_() : Context{});
    const QString name = QFileInfo(local).fileName();
    const QStringList arguments = mpremoteUploadArguments(port(), local, name);
    if (local.isEmpty() || !checkPort(arguments)) {
        return;
    }
    withMpremote([this, arguments, name] {
        runMpremote(arguments, true, kFileTimeoutMs, [this, name](bool ok, const QString&) {
            emit message(ok ? tr("Uploaded %1 to the board").arg(name) : tr("Could not upload %1").arg(name));
            if (ok) {
                loadDirectory({});
            }
        });
    });
}

void MicroPythonPanel::uploadProject() {
    if (!ready()) {
        return;
    }
    const QString root = context_ ? context_().projectRoot : QString();
    if (root.isEmpty()) {
        emit message(tr("Open a project folder first"));
        return;
    }
    // 走訪專案資料夾要讀磁碟，放到工作執行緒 / Walking the project reads the disk, so it runs on a worker thread.
    auto* watcher = new QFutureWatcher<MicroPythonProjectFiles>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        confirmProjectUpload(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([root] { return collectMicroPythonFiles(root); }));
}

void MicroPythonPanel::confirmProjectUpload(const MicroPythonProjectFiles& files) {
    if (files.files.isEmpty()) {
        emit message(tr("The project has no Python files to upload"));
        return;
    }
    const QLocale locale;
    QString text = tr("Upload %n Python file(s) (%1) to the board, keeping their folders? Files with the same names on "
                      "the board are replaced.", nullptr, static_cast<int>(files.files.size()))
                       .arg(locale.formattedDataSize(files.bytes));
    if (files.truncated) {
        text += QStringLiteral("\n\n") + tr("Only the files within the limit of %1 files and %2 are included.")
                                             .arg(kMaxMicroPythonUploadFiles)
                                             .arg(locale.formattedDataSize(kMaxMicroPythonUploadBytes));
    }
    QMessageBox* box = question(this, tr("Upload Project"), text);
    connect(box, &QMessageBox::finished, this, [this, uploads = files.files](int result) {
        if (result != QMessageBox::Yes) {
            return;
        }
        const QList<QStringList> batches = mpremoteUploadBatches(port(), uploads);
        if (!checkPort(batches.isEmpty() ? QStringList() : batches.first())) {
            return;
        }
        withMpremote([this, batches] {
            uploadBatches_ = batches;
            runUploadBatch(0);
        });
    });
    box->open();
}

void MicroPythonPanel::runUploadBatch(qsizetype index) {
    if (index >= uploadBatches_.size()) {
        uploadBatches_.clear();
        emit message(tr("The project was uploaded to the board"));
        loadDirectory({});
        return;
    }
    runMpremote(uploadBatches_.at(index), true, kUploadTimeoutMs, [this, index](bool ok, const QString&) {
        if (!ok) {
            uploadBatches_.clear();
            emit message(tr("Uploading the project failed"));
            return;
        }
        runUploadBatch(index + 1);
    });
}

void MicroPythonPanel::downloadSelected() {
    QTreeWidgetItem* item = files_->currentItem();
    if (item == nullptr || item->data(kNameColumn, kDirectoryRole).toBool()) {
        return;
    }
    const QString remote = item->data(kNameColumn, kPathRole).toString();
    const QString root = context_ ? context_().projectRoot : QString();
    auto* dialog = new QFileDialog(this, tr("Download from Board"), root.isEmpty() ? QDir::homePath() : root);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->selectFile(item->text(kNameColumn));
    connect(dialog, &QFileDialog::fileSelected, this, [this, remote](const QString& local) {
        if (!local.isEmpty()) {
            downloadTo(remote, local);
        }
    });
    dialog->open();
}

void MicroPythonPanel::downloadTo(const QString& remote, const QString& local) {
    const QStringList arguments = mpremoteDownloadArguments(port(), remote, local);
    if (!checkPort(arguments)) {
        return;
    }
    withMpremote([this, arguments, local] {
        runMpremote(arguments, true, kFileTimeoutMs, [this, local](bool ok, const QString&) {
            const QString path = QDir::toNativeSeparators(local);
            emit message(ok ? tr("Downloaded to %1").arg(path) : tr("Could not download to %1").arg(path));
        });
    });
}

void MicroPythonPanel::removeSelected() {
    if (QTreeWidgetItem* item = files_->currentItem()) {
        removeRemote(item->data(kNameColumn, kPathRole).toString(), item->data(kNameColumn, kDirectoryRole).toBool());
    }
}

void MicroPythonPanel::removeRemote(const QString& remote, bool directory) {
    const QStringList arguments = mpremoteRemoveArguments(port(), remote, directory);
    if (!checkPort(arguments) || !ready()) {
        return;
    }
    const QString text = directory ? tr("Delete the folder %1 from the board? Only an empty folder can be deleted.")
                                   : tr("Delete %1 from the board? This cannot be undone.");
    QMessageBox* box = question(this, tr("Delete"), text.arg(remote));
    connect(box, &QMessageBox::finished, this, [this, arguments, remote](int result) {
        if (result != QMessageBox::Yes) {
            return;
        }
        withMpremote([this, arguments, remote] {
            runMpremote(arguments, true, kFileTimeoutMs, [this, remote](bool ok, const QString&) {
                emit message(ok ? tr("Deleted %1").arg(remote) : tr("Could not delete %1").arg(remote));
                if (ok) {
                    loadDirectory(remote.section(u'/', 0, -2));
                }
            });
        });
    });
    box->open();
}

void MicroPythonPanel::appendOutput(const QString& text) {
    // ANSI 樣式與游標控制都拿掉，只留文字 / ANSI styles and cursor controls are dropped; only the text stays.
    QString plain;
    for (const AnsiSpan& span : ansi_.feed(text)) {
        plain += span.text;
    }
    plain.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    plain.replace(u'\r', u'\n');
    if (plain.isEmpty()) {
        return;
    }
    output_->moveCursor(QTextCursor::End);
    output_->insertPlainText(plain);
    output_->ensureCursorVisible();
}

void MicroPythonPanel::updateButtons() {
    const bool idle = !busy();
    for (QAction* action : {refresh_, run_, upload_, uploadProject_, reset_, repl_, refreshFiles_}) {
        action->setEnabled(idle);
    }
    stop_->setEnabled(process_ != nullptr);
    const QTreeWidgetItem* item = files_->currentItem();
    download_->setEnabled(idle && item != nullptr && !item->data(kNameColumn, kDirectoryRole).toBool());
    remove_->setEnabled(idle && item != nullptr);
}

}  // namespace je
