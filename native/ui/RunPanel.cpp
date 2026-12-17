#include "ui/RunPanel.h"

#include "ui/Theme.h"
#include "ui/TestsPanel.h"

#include <QHeaderView>
#include <QPushButton>
#include <QTreeWidget>

#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kStopWaitMs = 1000;

QToolButton* toolButton(QWidget* parent, const QString& text, const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    button->setAutoRaise(true);
    return button;
}

QColor ansiColour(int value) {
    const unsigned int rgb = (value & AnsiStyle::kRgbFlag) != 0 ? static_cast<unsigned int>(value) & 0xffffffU
                                                                : AnsiParser::paletteRgb(value);
    return QColor::fromRgb(rgb);
}

}  // namespace

RunConsole::RunConsole(QWidget* parent)
    : QWidget(parent),
      output_(new QPlainTextEdit(this)),
      input_(new QLineEdit(this)),
      rerunButton_(toolButton(this, tr("Rerun"), tr("Run again"))),
      stopButton_(toolButton(this, tr("Stop"), tr("Stop the program"))) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    QToolButton* clearButton = toolButton(this, tr("Clear"), tr("Clear the output"));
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
    output_->setReadOnly(true);
    output_->setFont(editorFont());
    output_->setMaximumBlockCount(kMaxOutputLines);
    output_->setLineWrapMode(QPlainTextEdit::NoWrap);
    output_->viewport()->installEventFilter(this);
    input_->setFont(editorFont());
    input_->setPlaceholderText(tr("Input for the program (Enter sends a line)"));
    input_->setEnabled(false);
    stopButton_->setEnabled(false);
    rerunButton_->setEnabled(false);
    connect(rerunButton_, &QToolButton::clicked, this, [this] { run(command_); });
    connect(stopButton_, &QToolButton::clicked, this, &RunConsole::stop);
    connect(clearButton, &QToolButton::clicked, this, &RunConsole::clear);
    connect(input_, &QLineEdit::returnPressed, this, &RunConsole::sendInput);
    // 縮放與換字型時跟著編輯器 / Follow the editors when the font is zoomed or changed.
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] {
        output_->setFont(editorFont());
        input_->setFont(editorFont());
    });
}

RunConsole::~RunConsole() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(kStopWaitMs);
    }
}

bool RunConsole::isRunning() const {
    return process_ != nullptr && process_->state() != QProcess::NotRunning;
}

void RunConsole::clear() {
    output_->clear();
    pendingCarriageReturn_ = false;
}

void RunConsole::run(const RunCommand& command) {
    if (isRunning()) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(kStopWaitMs);
        process_->deleteLater();
        process_ = nullptr;
    }
    command_ = command;
    clear();
    append(QStringLiteral("%1 %2\n").arg(QDir::toNativeSeparators(command.program), command.arguments.join(u' ')), false);
    process_ = new QProcess(this);
    QProcessEnvironment environment = command.environment;
    // 讓 Python 立即輸出且一律用 UTF-8，輸出才不會卡住或亂碼
    // Unbuffered UTF-8 output from Python, so nothing is held back or garbled.
    environment.insert("PYTHONUNBUFFERED", "1");
    environment.insert("PYTHONIOENCODING", "utf-8");
    process_->setProcessEnvironment(environment);
    process_->setWorkingDirectory(command.workingDirectory);
    stdoutDecoder_ = QStringDecoder(QStringDecoder::Utf8);
    stderrDecoder_ = QStringDecoder(QStringDecoder::Utf8);
    stdoutAnsi_.reset();
    stderrAnsi_.reset();
    connect(process_, &QProcess::readyReadStandardOutput, this,
            [this] { append(stdoutDecoder_.decode(process_->readAllStandardOutput()), false); });
    connect(process_, &QProcess::readyReadStandardError, this,
            [this] { append(stderrDecoder_.decode(process_->readAllStandardError()), true); });
    connect(process_, &QProcess::finished, this, &RunConsole::onFinished);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            append(tr("Could not start: %1\n").arg(process_->errorString()), true);
            onFinished(-1, QProcess::CrashExit);
        }
    });
    if (command.nativeArguments.isEmpty()) {
        process_->start(command.program, command.arguments);
    } else {
        process_->setProgram(command.program);
        process_->setNativeArguments(command.nativeArguments);
        process_->start();
    }
    stopButton_->setEnabled(true);
    rerunButton_->setEnabled(true);
    input_->setEnabled(true);
    emit runningChanged(true);
}

void RunConsole::rerun() {
    if (!command_.program.isEmpty()) {
        run(command_);
    }
}

void RunConsole::stop() {
    if (isRunning()) {
        process_->kill();
    }
}

void RunConsole::sendInput() {
    if (!isRunning()) {
        return;
    }
    const QString line = input_->text();
    input_->clear();
    append(line + u'\n', false);
    process_->write((line + u'\n').toUtf8());
}

void RunConsole::onFinished(int exitCode, QProcess::ExitStatus status) {
    if (process_ == nullptr) {
        return;
    }
    const QString summary = status == QProcess::CrashExit ? tr("\nProcess stopped\n")
                                                          : tr("\nProcess finished with exit code %1\n").arg(exitCode);
    append(summary, exitCode != 0 || status == QProcess::CrashExit);
    process_->deleteLater();
    process_ = nullptr;
    stopButton_->setEnabled(false);
    input_->setEnabled(false);
    emit runningChanged(false);
}

QTextCharFormat RunConsole::formatFor(const AnsiStyle& style, bool error) const {
    const Theme& theme = currentTheme();
    QTextCharFormat format;
    QColor foreground = style.foreground >= 0 ? ansiColour(style.foreground) : (error ? theme.errorUnderline : theme.foreground);
    QColor background = style.background >= 0 ? ansiColour(style.background) : QColor();
    if (style.inverse) {
        std::swap(foreground, background);
        if (!foreground.isValid()) {
            foreground = theme.editorBackground;
        }
    }
    format.setForeground(foreground);
    if (background.isValid()) {
        format.setBackground(background);
    }
    if (style.bold) {
        format.setFontWeight(QFont::Bold);
    }
    format.setFontItalic(style.italic);
    format.setFontUnderline(style.underline);
    return format;
}

void RunConsole::insertPlain(QTextCursor& cursor, const QString& text, const QTextCharFormat& format) {
    // \r 而後面不是 \n：回到行首覆寫，像 tqdm 之類的進度列
    // A \r not followed by \n returns to the line start and overwrites it, as progress bars such as tqdm expect.
    qsizetype start = 0;
    for (qsizetype i = 0; i <= text.size(); ++i) {
        const bool end = i == text.size();
        if (!end && text[i] != u'\r' && text[i] != u'\n') {
            continue;
        }
        const QString piece = text.mid(start, i - start);
        if (!piece.isEmpty() && pendingCarriageReturn_) {
            cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            pendingCarriageReturn_ = false;
        }
        cursor.insertText(piece, format);
        if (!end && text[i] == u'\n') {
            cursor.insertText(QStringLiteral("\n"), format);
            pendingCarriageReturn_ = false;
        } else if (!end) {
            pendingCarriageReturn_ = true;
        }
        start = i + 1;
    }
}

void RunConsole::append(const QString& text, bool error) {
    QScrollBar* bar = output_->verticalScrollBar();
    const bool atBottom = bar->value() == bar->maximum();
    QTextCursor cursor(output_->document());
    cursor.movePosition(QTextCursor::End);
    AnsiParser& parser = error ? stderrAnsi_ : stdoutAnsi_;
    for (const AnsiSpan& span : parser.feed(text)) {
        insertPlain(cursor, span.text, formatFor(span.style, error));
    }
    if (atBottom) {
        bar->setValue(bar->maximum());
    }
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
    QString path = match.captured(1);
    if (QDir::isRelativePath(path)) {
        path = QDir(command_.workingDirectory).filePath(path);
    }
    const int column = match.lastCapturedIndex() >= 3 ? std::max(0, match.captured(3).toInt() - 1) : 0;
    emit locationActivated(path, match.captured(2).toInt() - 1, column);
    return true;
}

bool RunConsole::eventFilter(QObject* watched, QEvent* event) {
    if (watched == output_->viewport() && event->type() == QEvent::MouseButtonDblClick) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (jumpToLocation(output_->cursorForPosition(mouse->position().toPoint()).block().text())) {
            return true;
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
    return console;
}

void RunPanel::run(const QString& title, const RunCommand& command) {
    RunConsole* console = consoleFor(title);
    tabs_->setCurrentWidget(console);
    console->run(command);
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
    auto* layout = new QVBoxLayout(this);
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
                tests_->stop();
            } else {
                run_->stopTitled(name);
            }
        }
    });
    connect(list_, &QTreeWidget::currentItemChanged, this, [this, start, stop](QTreeWidgetItem* item) {
        const int index = list_->indexOfTopLevelItem(item);
        const bool test = item && item->data(0, Qt::UserRole).toBool();
        const bool active = item && (test ? tests_->runningTitle() == item->text(0) : run_->runningTitles().contains(item->text(0)));
        start->setEnabled(index >= 0 && index < configs_.size() && !active && !(test && tests_->isRunning()));
        stop->setEnabled(active);
    });
    connect(list_, &QTreeWidget::itemActivated, start, &QPushButton::click);
    connect(run_, &RunPanel::runningChanged, this, &ServicesPanel::refresh);
    connect(tests_, &TestsPanel::runningChanged, this, &ServicesPanel::refresh);
    start->setEnabled(false);
    stop->setEnabled(false);
}

void ServicesPanel::setConfigs(const QList<RunConfig>& configs) {
    configs_ = configs;
    refresh();
}

void ServicesPanel::refresh() {
    const QString selected = list_->currentItem() ? list_->currentItem()->text(0) : QString();
    list_->clear();
    QStringList running = run_->runningTitles();
    QString test = tests_->runningTitle();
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
        const bool active = isTest ? !test.isEmpty() && test == config.name : running.removeOne(config.name);
        if (isTest && active) {
            test.clear();
        }
        add(config.name, isTest, active, config.target);
    }
    // 保留臨時執行與已刪除設定的停止按鈕 / Keep temporary jobs and removed configurations stoppable.
    for (const QString& name : std::as_const(running)) {
        add(name, false, true, {});
    }
    if (!test.isEmpty()) {
        add(test, true, true, {});
    }
    list_->setCurrentItem(current ? current : list_->topLevelItem(0));
}

}  // namespace je
