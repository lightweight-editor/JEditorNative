#include "ui/RunPanel.h"
#include "ui/EmptyHint.h"
#include "ui/IconButton.h"
#include "ui/ItemViewKeys.h"

#include "core/BackgroundTasks.h"
#include "core/BeforeLaunch.h"
#include "core/FrameworkRun.h"
#include "core/RemoteRun.h"
#include "ui/ConsoleOutput.h"
#include "ui/DockerPanel.h"
#include "ui/UiMetrics.h"

#include "ui/Theme.h"
#include "ui/TestsPanel.h"

#include <QHeaderView>
#include <QPushButton>
#include <QTreeWidget>

#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace je {

namespace {

// 滑鼠下的網址（伺服器印出的 http://127.0.0.1:8000 之類）/ The URL under the mouse, such as the
// http://127.0.0.1:8000 a server prints.
QString urlUnder(const QPlainTextEdit* output, const QPoint& position) {
    const QTextCursor cursor = output->cursorForPosition(position);
    return consoleUrlAt(cursor.block().text(), cursor.positionInBlock());
}

QToolButton* toolButton(QWidget* parent, IconId id, const QString& text, const QString& tip, IconTone tone = IconTone::Normal) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    return showIconOnly(button, id, tone);
}

}  // namespace

RunConsole::RunConsole(QWidget* parent)
    : QWidget(parent),
      output_(new ConsoleOutput(this)),
      input_(new QLineEdit(this)),
      rerunButton_(toolButton(this, IconId::Rerun, tr("Rerun"), tr("Run again"), IconTone::Success)),
      stopButton_(toolButton(this, IconId::Stop, tr("Stop"), tr("Stop the program"), IconTone::Error)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    QToolButton* clearButton = toolButton(this, IconId::Trash, tr("Clear"), tr("Clear the output"));
    bar->addWidget(rerunButton_);
    bar->addWidget(stopButton_);
    bar->addWidget(clearButton);
    bar->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(output_, 1);
    layout->addWidget(input_);
    output_->viewport()->installEventFilter(this);
    // 網址在滑鼠經過時變成手形，按一下在瀏覽器開 / URLs show a hand cursor and open in the browser on a click.
    output_->viewport()->setMouseTracking(true);
    input_->setFont(editorFont());
    input_->setPlaceholderText(tr("Input for the program (Enter sends a line)"));
    input_->setEnabled(false);
    stopButton_->setEnabled(false);
    rerunButton_->setEnabled(false);
    connect(rerunButton_, &QToolButton::clicked, this, &RunConsole::rerun);
    connect(stopButton_, &QToolButton::clicked, this, &RunConsole::stop);
    connect(clearButton, &QToolButton::clicked, this, &RunConsole::clear);
    connect(input_, &QLineEdit::returnPressed, this, &RunConsole::sendInput);
    // 縮放與換字型時跟著編輯器 / Follow the editors when the font is zoomed or changed.
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] {
        input_->setFont(editorFont());
    });
}

bool RunConsole::isRunning() const {
    return process_ != nullptr;
}

void RunConsole::clear() {
    if (process_) {
        process_->clearOutput();
    }
    output_->clear();
}

ConsoleProcess* RunConsole::run(const RunCommand& command, RunOptions options) {
    delete process_;
    process_ = nullptr;
    if (!options.keepOutput) {
        output_->clear();
    }
    const auto text = !options.displayCommand.isEmpty() ? options.displayCommand
                      : command.remote ? remoteDisplayText(command, options.directory ? options.directory->path() : QString())
                                       : QStringLiteral("%1 %2").arg(QDir::toNativeSeparators(command.program),
                                                                     command.arguments.join(u' '));
    output_->appendText(text + u'\n');
    rerun_ = std::move(options.rerun);
    openLocation_ = std::move(options.openLocation);
    // 有專用的重跑程序時，不保留傳輸用的指令和參數。
    // A custom rerun owns its launch. Do not retain the transport command or its arguments.
    command_ = rerun_ ? RunCommand{} : command;
    command_.workingDirectory = command.workingDirectory;
    command_.remote = command.remote;
    process_ = new ConsoleProcess(command, this, std::move(options.directory));
    const auto title = options.title.isEmpty() ? QFileInfo(command.program).fileName() : options.title;
    const auto task = BackgroundTasks::instance().start(process_, tr("Run %1").arg(title),
                                                        [process = process_] { process->stop(); });
    connect(process_, &ConsoleProcess::finished, this, [task] { BackgroundTasks::instance().finish(task); });
    if (options.hidden.isEmpty()) {
        connect(process_, &ConsoleProcess::received, output_, &ConsoleOutput::appendBatch);
    } else {
        connect(process_, &ConsoleProcess::received, output_, [this, hidden = options.hidden](QList<ConsoleSpan> spans, bool truncated) {
            for (ConsoleSpan& span : spans) {
                for (const QString& value : hidden) {
                    span.text.replace(value, QStringLiteral("•••"));
                }
            }
            output_->appendBatch(spans, truncated);
        });
    }
    connect(process_, &ConsoleProcess::finished, this, &RunConsole::onFinished);
    stopButton_->setEnabled(true);
    rerunButton_->setEnabled(true);
    input_->setEnabled(true);
    emit runningChanged(true);
    return process_;
}

void RunConsole::rerun() {
    if (auto rerun = rerun_) {
        rerun();
    } else if (!command_.program.isEmpty()) {
        run(command_);
    }
}

void RunConsole::stop() {
    if (isRunning()) {
        process_->stop();
    }
}

void RunConsole::sendInput() {
    if (!isRunning()) {
        return;
    }
    const QString line = input_->text();
    input_->clear();
    output_->appendText(line + u'\n', false);
    process_->writeInput((line + u'\n').toUtf8());
}

void RunConsole::onFinished(int exitCode, bool crashed, const QString& launchError) {
    if (process_ == nullptr) {
        return;
    }
    if (!launchError.isEmpty()) {
        output_->appendText(tr("Could not start: %1\n").arg(launchError), true);
    }
    const QString summary = crashed ? tr("\nProcess stopped\n")
                                    : tr("\nProcess finished with exit code %1\n").arg(exitCode);
    output_->appendText(summary, exitCode != 0 || crashed);
    process_->deleteLater();
    process_ = nullptr;
    stopButton_->setEnabled(false);
    input_->setEnabled(false);
    emit ended(exitCode, crashed);
    emit runningChanged(false);
}

bool RunConsole::jumpToLocation(const QString& line) {
    // Python 的追蹤訊息：File "path", line N；或常見的 path:line:col
    // A Python traceback line, File "path", line N, or the common path:line:col.
    static const QRegularExpression traceback(QStringLiteral(R"re(File "([^"]+)", line (\d+))re"));
    static const QRegularExpression compact(QStringLiteral(R"re(^([A-Za-z]:[\\/][^:]+|[^:\s][^:]*):(\d+)(?::(\d+))?)re"));
    QRegularExpressionMatch match = traceback.match(line);
    if (!match.hasMatch()) {
        match = compact.match(line.trimmed());
    }
    if (!match.hasMatch()) {
        return false;
    }
    QString path = localOutputPath(command_, match.captured(1));
    const int row = match.captured(2).toInt() - 1;
    const int column = match.lastCapturedIndex() >= 3 ? std::max(0, match.captured(3).toInt() - 1) : 0;
    if (openLocation_) {
        openLocation_(path, row, column);
        return true;
    }
    if (QDir::isRelativePath(path)) {
        path = QDir(command_.workingDirectory).filePath(path);
    }
    emit locationActivated(path, row, column);
    return true;
}

bool RunConsole::eventFilter(QObject* watched, QEvent* event) {
    if (watched == output_->viewport() && event->type() == QEvent::MouseButtonDblClick) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (jumpToLocation(output_->cursorForPosition(mouse->position().toPoint()).block().text())) {
            return true;
        }
    }
    if (watched == output_->viewport() && event->type() == QEvent::MouseMove) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const bool link = mouse->buttons() == Qt::NoButton && !urlUnder(output_, mouse->position().toPoint()).isEmpty();
        output_->viewport()->setCursor(link ? Qt::PointingHandCursor : Qt::IBeamCursor);
    }
    // 拖曳選字時不開網址 / A drag that selects text does not open the URL.
    if (watched == output_->viewport() && event->type() == QEvent::MouseButtonRelease) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QString url = urlUnder(output_, mouse->position().toPoint());
        if (mouse->button() == Qt::LeftButton && !url.isEmpty() && !output_->textCursor().hasSelection()) {
            QDesktopServices::openUrl(QUrl(url));
        }
    }
    return QWidget::eventFilter(watched, event);
}

RunPanel::RunPanel(QWidget* parent) : QWidget(parent), tabs_(new QTabWidget(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs_);
    tabs_->setDocumentMode(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &RunPanel::closeConsole);
    EmptyHint::over(tabs_, tr("Run a file or a configuration to see its output here"));
}

RunConsole* RunPanel::consoleFor(const QString& title) {
    for (int i = 0; i < tabs_->count(); ++i) {
        if (tabs_->tabText(i) == title) {
            return qobject_cast<RunConsole*>(tabs_->widget(i));
        }
    }
    auto* console = new RunConsole(tabs_);
    tabs_->addTab(console, title);
    connect(console, &RunConsole::locationActivated, this, &RunPanel::locationActivated);
    connect(console, &RunConsole::runningChanged, this, [this, title](bool running) {
        emit runningChanged(isRunning());
        if (!running) {
            emit runFinished(title);
        }
    });
    connect(console, &RunConsole::ended, this,
            [this, title](int exitCode, bool crashed) { emit runEnded(title, exitCode, crashed); });
    return console;
}

ConsoleProcess* RunPanel::run(const QString& title, const RunCommand& command, RunOptions options) {
    RunConsole* console = consoleFor(title);
    tabs_->setCurrentWidget(console);
    options.title = title;
    return console->run(command, std::move(options));
}

bool RunPanel::rerunCurrent() {
    auto* console = qobject_cast<RunConsole*>(tabs_->currentWidget());
    if (console == nullptr) {
        return false;
    }
    console->rerun();
    return true;
}

QStringList RunPanel::runningTitles() const {
    QStringList titles;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (auto* console = qobject_cast<RunConsole*>(tabs_->widget(i)); console != nullptr && console->isRunning()) {
            titles.append(tabs_->tabText(i));
        }
    }
    return titles;
}

void RunPanel::stopTitled(const QString& title) {
    for (int i = 0; i < tabs_->count(); ++i) {
        auto* console = qobject_cast<RunConsole*>(tabs_->widget(i));
        if (console != nullptr && tabs_->tabText(i) == title) {
            console->stop();
        }
    }
}

void RunPanel::stop() {
    if (auto* console = qobject_cast<RunConsole*>(tabs_->currentWidget()); console != nullptr && console->isRunning()) {
        console->stop();
        return;
    }
    // 前置工作在兩步之間（例如準備下一個設定）沒有程式可停，直接取消整串。
    // Between two before-launch steps (preparing the next configuration, say) nothing runs, so cancel the chain.
    bool cancelled = false;
    for (auto* chain : findChildren<BeforeLaunchChain*>(Qt::FindDirectChildrenOnly)) {
        if (chain->isActive()) {
            chain->cancel();
            cancelled = true;
        }
    }
    if (cancelled) {
        return;
    }
    // 目前分頁沒在跑時，停掉任何一個還在跑的 / When the current tab is idle, stop any run still going.
    for (int i = 0; i < tabs_->count(); ++i) {
        if (auto* console = qobject_cast<RunConsole*>(tabs_->widget(i)); console != nullptr && console->isRunning()) {
            console->stop();
            return;
        }
    }
}

bool RunPanel::isRunning() const {
    for (int i = 0; i < tabs_->count(); ++i) {
        if (auto* console = qobject_cast<RunConsole*>(tabs_->widget(i)); console != nullptr && console->isRunning()) {
            return true;
        }
    }
    return false;
}

void RunPanel::closeConsole(int index) {
    QWidget* console = tabs_->widget(index);
    tabs_->removeTab(index);
    console->deleteLater();
    emit runningChanged(isRunning());
}

ServicesPanel::ServicesPanel(RunPanel* run, TestsPanel* tests, QWidget* parent)
    : QWidget(parent), run_(run), tests_(tests), list_(new QTreeWidget(this)) {
    // 分頁：執行設定，以及第一次打開才建立的 Docker / Pages: run configurations, and Docker created on first open.
    auto* pages = new QTabWidget(this);
    auto* runPage = new QWidget(pages);
    auto* dockerPage = new QWidget(pages);
    pages->addTab(runPage, tr("Run Configurations"));
    pages->addTab(dockerPage, tr("Docker"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(pages);
    connect(pages, &QTabWidget::currentChanged, this, [this, pages, dockerPage](int index) {
        if (pages->widget(index) == dockerPage) {
            showDocker(dockerPage);
        }
    });
    auto* layout = new QVBoxLayout(runPage);
    auto* controls = new QHBoxLayout;
    auto* start = new QPushButton(tr("Run"), this);
    auto* stop = new QPushButton(tr("Stop"), this);
    auto* edit = new QPushButton(tr("Edit Configurations…"), this);
    controls->addWidget(start);
    controls->addWidget(stop);
    controls->addStretch();
    controls->addWidget(edit);
    layout->addLayout(controls);
    list_->setHeaderLabels({tr("Configuration"), tr("Status"), tr("Target")});
    list_->setRootIsDecorated(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    layout->addWidget(list_);
    setFocusProxy(list_);
    connect(edit, &QPushButton::clicked, this, &ServicesPanel::editRequested);
    connect(start, &QPushButton::clicked, this, [this] {
        const int index = list_->indexOfTopLevelItem(list_->currentItem());
        if (index >= 0 && index < configs_.size()) {
            const RunConfig config = configs_.at(index);
            emit runRequested(config);
        }
    });
    connect(stop, &QPushButton::clicked, this, [this] {
        if (auto* item = list_->currentItem()) {
            const QString name = item->text(0);
            if (item->data(0, Qt::UserRole).toBool()) {
                tests_->stopTitled(name);
            } else {
                run_->stopTitled(name);
            }
        }
    });
    connect(list_, &QTreeWidget::currentItemChanged, this, [this, start, stop](QTreeWidgetItem* item) {
        const int index = list_->indexOfTopLevelItem(item);
        const bool test = item && item->data(0, Qt::UserRole).toBool();
        const bool active = item && (test ? tests_->runningTitles().contains(item->text(0)) : run_->runningTitles().contains(item->text(0)));
        start->setEnabled(index >= 0 && index < configs_.size() && !active);
        stop->setEnabled(active);
    });
    activateOnReturn(list_);
    connect(list_, &QTreeWidget::itemActivated, start, &QPushButton::click);
    connect(run_, &RunPanel::runningChanged, this, &ServicesPanel::refresh);
    connect(tests_, &TestsPanel::runningChanged, this, &ServicesPanel::refresh);
    start->setEnabled(false);
    stop->setEnabled(false);
}

void ServicesPanel::showDocker(QWidget* page) {
    if (page->findChild<DockerPanel*>()) {
        return;
    }
    auto* docker = new DockerPanel(project_, {}, page);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(docker);
    connect(docker, &DockerPanel::message, this, &ServicesPanel::message);
}

void ServicesPanel::setConfigs(const QList<RunConfig>& configs) {
    configs_ = configs;
    refresh();
}

void ServicesPanel::refresh() {
    const QString selected = list_->currentItem() ? list_->currentItem()->text(0) : QString();
    list_->clear();
    QStringList running = run_->runningTitles();
    QStringList testing = tests_->runningTitles();
    QTreeWidgetItem* current = nullptr;
    const auto add = [&](const QString& name, bool isTest, bool active, const QString& target) {
        auto* item = new QTreeWidgetItem(list_, {name, active ? tr("Running") : tr("Idle"), target});
        item->setData(0, Qt::UserRole, isTest);
        if (name == selected) {
            current = item;
        }
    };
    for (const RunConfig& config : std::as_const(configs_)) {
        const bool isTest = isTestKind(config.kind);
        const bool active = isTest ? testing.removeOne(config.name) : running.removeOne(config.name);
        add(config.name, isTest, active, config.target);
    }
    // 保留臨時執行與已刪除設定的停止按鈕 / Keep temporary jobs and removed configurations stoppable.
    for (const QString& name : std::as_const(running)) {
        add(name, false, true, {});
    }
    for (const QString& name : std::as_const(testing)) {
        add(name, true, true, {});
    }
    list_->setCurrentItem(current ? current : list_->topLevelItem(0));
}

}  // namespace je
