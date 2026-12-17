#include "ui/RunPanel.h"

#include "ui/Theme.h"

#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kStopWaitMs = 1000;

}  // namespace

RunPanel::RunPanel(QWidget* parent)
    : QWidget(parent),
      output_(new QPlainTextEdit(this)),
      title_(new QLabel(this)),
      rerunButton_(new QToolButton(this)),
      stopButton_(new QToolButton(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    rerunButton_->setText(tr("Rerun"));
    stopButton_->setText(tr("Stop"));
    auto* clearButton = new QToolButton(this);
    clearButton->setText(tr("Clear"));
    bar->addWidget(title_, 1);
    bar->addWidget(rerunButton_);
    bar->addWidget(stopButton_);
    bar->addWidget(clearButton);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(output_);
    output_->setReadOnly(true);
    output_->setFont(editorFont());
    output_->setMaximumBlockCount(kMaxOutputLines);
    output_->setLineWrapMode(QPlainTextEdit::NoWrap);
    output_->viewport()->installEventFilter(this);
    stopButton_->setEnabled(false);
    rerunButton_->setEnabled(false);
    connect(rerunButton_, &QToolButton::clicked, this, [this] { run(program_, arguments_, workingDirectory_, runTitle_); });
    connect(stopButton_, &QToolButton::clicked, this, &RunPanel::stop);
    connect(clearButton, &QToolButton::clicked, output_, &QPlainTextEdit::clear);
}

RunPanel::~RunPanel() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(kStopWaitMs);
    }
}

bool RunPanel::isRunning() const {
    return process_ != nullptr && process_->state() != QProcess::NotRunning;
}

void RunPanel::run(const QString& program, const QStringList& arguments, const QString& workingDirectory,
                   const QString& title) {
    if (isRunning()) {
        stop();
    }
    program_ = program;
    arguments_ = arguments;
    workingDirectory_ = workingDirectory;
    runTitle_ = title;
    output_->clear();
    title_->setText(title);
    append(QStringLiteral("%1 %2\n").arg(QDir::toNativeSeparators(program), arguments.join(u' ')), false);
    process_ = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // 讓 Python 立即輸出且一律用 UTF-8，輸出才不會卡住或亂碼
    // Unbuffered UTF-8 output from Python, so nothing is held back or garbled.
    environment.insert("PYTHONUNBUFFERED", "1");
    environment.insert("PYTHONIOENCODING", "utf-8");
    process_->setProcessEnvironment(environment);
    process_->setWorkingDirectory(workingDirectory);
    stdoutDecoder_ = QStringDecoder(QStringDecoder::Utf8);
    stderrDecoder_ = QStringDecoder(QStringDecoder::Utf8);
    connect(process_, &QProcess::readyReadStandardOutput, this,
            [this] { append(stdoutDecoder_.decode(process_->readAllStandardOutput()), false); });
    connect(process_, &QProcess::readyReadStandardError, this,
            [this] { append(stderrDecoder_.decode(process_->readAllStandardError()), true); });
    connect(process_, &QProcess::finished, this, &RunPanel::onFinished);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            append(tr("Could not start: %1\n").arg(process_->errorString()), true);
            onFinished(-1, QProcess::CrashExit);
        }
    });
    process_->start(program, arguments);
    stopButton_->setEnabled(true);
    rerunButton_->setEnabled(true);
    emit runningChanged(true);
}

void RunPanel::stop() {
    if (isRunning()) {
        process_->kill();
    }
}

void RunPanel::onFinished(int exitCode, QProcess::ExitStatus status) {
    if (process_ == nullptr) {
        return;
    }
    const QString summary = status == QProcess::CrashExit ? tr("\nProcess stopped\n")
                                                          : tr("\nProcess finished with exit code %1\n").arg(exitCode);
    append(summary, exitCode != 0 || status == QProcess::CrashExit);
    process_->deleteLater();
    process_ = nullptr;
    stopButton_->setEnabled(false);
    emit runningChanged(false);
}

void RunPanel::append(const QString& text, bool error) {
    QScrollBar* bar = output_->verticalScrollBar();
    const bool atBottom = bar->value() == bar->maximum();
    QTextCursor cursor(output_->document());
    cursor.movePosition(QTextCursor::End);
    QTextCharFormat format;
    format.setForeground(error ? darkTheme().errorUnderline : darkTheme().foreground);
    QString normalised = text;
    normalised.remove(u'\r');
    cursor.insertText(normalised, format);
    if (atBottom) {
        bar->setValue(bar->maximum());
    }
}

bool RunPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == output_->viewport() && event->type() == QEvent::MouseButtonDblClick) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QString line = output_->cursorForPosition(mouse->position().toPoint()).block().text();
        // Python 的追蹤訊息：File "path", line N；或常見的 path:line:col
        // A Python traceback line, File "path", line N, or the common path:line:col.
        static const QRegularExpression traceback(QStringLiteral(R"re(File "([^"]+)", line (\d+))re"));
        static const QRegularExpression compact(QStringLiteral(R"re(^([A-Za-z]:[\\/][^:]+|[^:\s][^:]*):(\d+)(?::(\d+))?)re"));
        QRegularExpressionMatch match = traceback.match(line);
        if (!match.hasMatch()) {
            match = compact.match(line.trimmed());
        }
        if (match.hasMatch()) {
            QString path = match.captured(1);
            if (QDir::isRelativePath(path)) {
                path = QDir(workingDirectory_).filePath(path);
            }
            const int column = match.lastCapturedIndex() >= 3 ? std::max(0, match.captured(3).toInt() - 1) : 0;
            emit locationActivated(path, match.captured(2).toInt() - 1, column);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace je
