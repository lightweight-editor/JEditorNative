#include "ui/BytecodeViewer.h"

#include "core/ProcessCleanup.h"
#include "core/PythonPackages.h"
#include "ui/UiMetrics.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <utility>

namespace je {

namespace {

constexpr int kTimeoutMs = 30000;
// 超大檔案的反組譯可能有數十 MB：超過就停，不讓文字區吃光記憶體
// Disassembling a huge file can produce tens of megabytes: stop past this so the view never eats the memory.
constexpr qsizetype kMaxOutputBytes = qsizetype{16} * 1024 * 1024;
constexpr int kWidthUnits = 60;
constexpr int kHeightUnits = 36;

}  // namespace

BytecodeViewer::BytecodeViewer(std::function<QString()> interpreter, std::function<std::optional<BytecodeSource>()> source,
                               const QFont& font, QWidget* parent)
    : QDialog(parent), interpreter_(std::move(interpreter)), source_(std::move(source)), status_(new QLabel(this)),
      output_(new QPlainTextEdit(this)), refreshButton_(new QPushButton(tr("Refresh"), this)), timeout_(new QTimer(this)) {
    setWindowTitle(tr("Python Bytecode"));
    output_->setObjectName(QStringLiteral("bytecodeOutput"));
    output_->setReadOnly(true);
    output_->setLineWrapMode(QPlainTextEdit::NoWrap);
    output_->setFont(font);
    status_->setObjectName(QStringLiteral("bytecodeStatus"));
    auto* bar = new QHBoxLayout;
    bar->addWidget(status_, 1);
    bar->addWidget(refreshButton_);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(bar);
    layout->addWidget(output_, 1);
    resize(uiUnit() * kWidthUnits, uiUnit() * kHeightUnits);
    timeout_->setSingleShot(true);
    timeout_->setInterval(kTimeoutMs);
    connect(timeout_, &QTimer::timeout, this, [this] {
        if (process_ != nullptr) {
            process_->kill();
        }
    });
    connect(refreshButton_, &QPushButton::clicked, this, &BytecodeViewer::refresh);
}

BytecodeViewer::~BytecodeViewer() {
    retireProcess(process_, this);
}

void BytecodeViewer::refresh() {
    retireProcess(std::exchange(process_, nullptr), this);
    timeout_->stop();
    const std::optional<BytecodeSource> source = source_();
    if (!source) {
        status_->setText(tr("The editor was closed."));
        return;
    }
    const QString python = interpreter_();
    if (python.isEmpty() || !QFileInfo(python).isFile()) {
        status_->setText(tr("No Python interpreter is configured for this project."));
        return;
    }
    setWindowTitle(tr("Python Bytecode: %1").arg(QFileInfo(source->name).fileName()));
    start(python, *source);
}

void BytecodeViewer::start(const QString& python, const BytecodeSource& source) {
    stdout_.clear();
    stderr_.clear();
    tooLarge_ = false;
    status_->setText(tr("Disassembling…"));
    auto* process = new QProcess(this);
    process_ = process;
    const auto collect = [this, process](QByteArray& buffer, QByteArray chunk) {
        buffer.append(chunk);
        if (stdout_.size() + stderr_.size() > kMaxOutputBytes) {
            tooLarge_ = true;
            process->kill();
        }
    };
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, collect] { collect(stdout_, process->readAllStandardOutput()); });
    connect(process, &QProcess::readyReadStandardError, this, [this, process, collect] { collect(stderr_, process->readAllStandardError()); });
    connect(process, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) { finish(exitCode, status != QProcess::NormalExit); });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        // 啟動失敗不會有 finished，要在這裡收尾 / A failed start never emits finished, so clean up here.
        if (error == QProcess::FailedToStart && process_ == process) {
            timeout_->stop();
            status_->setText(tr("Could not start: %1").arg(process->errorString()));
            process->deleteLater();
            process_ = nullptr;
        }
    });
    const QStringList command = bytecodeCommand(python, source.name);
    timeout_->start();
    process->start(command.first(), command.mid(1));
    process->write(source.text.toUtf8());
    process->closeWriteChannel();
}

void BytecodeViewer::finish(int exitCode, bool crashed) {
    timeout_->stop();
    if (process_ != nullptr) {
        stdout_.append(process_->readAllStandardOutput());
        stderr_.append(process_->readAllStandardError());
        process_->deleteLater();
        process_ = nullptr;
    }
    QString text = QString::fromUtf8(stdout_);
    const QString errors = QString::fromUtf8(stderr_).trimmed();
    if (!errors.isEmpty()) {
        text += (text.isEmpty() ? QString() : QStringLiteral("\n")) + errors;
    }
    // 重新整理時留在原來的位置，比對前後差異比較方便 / Keep the scroll position on refresh, so before and after compare easily.
    const int scroll = output_->verticalScrollBar()->value();
    output_->setPlainText(text);
    output_->verticalScrollBar()->setValue(scroll);
    if (tooLarge_) {
        status_->setText(tr("The output was too large and was cut short."));
    } else if (crashed) {
        status_->setText(tr("Python stopped before finishing (time limit or crash)."));
    } else {
        status_->setText(exitCode == 0 ? QString() : tr("Python exited with code %1.").arg(exitCode));
    }
}

}  // namespace je
