// MainWindow 的效能腳本（對應 JetBrains 的 Performance Testing 外掛）：說明 › 執行效能腳本，每一步量時間與記憶體。
// The performance script part of MainWindow (the counterpart of JetBrains' Performance Testing plugin): Help › Run
// Performance Script times each step and records memory.

#include "ui/MainWindow.h"

#include "core/PerfScript.h"
#include "ui/CodeEditor.h"
#include "ui/PerfRunner.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr qint64 kMaxScriptBytes = 1024 * 1024;
constexpr int kReportWidthChars = 100;
constexpr int kReportHeightLines = 25;

}  // namespace

void MainWindow::runPerformanceScript() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Run Performance Script"), projectRoot_,
                                                      tr("Performance scripts (*.perf *.txt);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const PerfScript script = parsePerfScript(watcher->result());
        if (!script.errors.isEmpty() || script.steps.isEmpty()) {
            QMessageBox::warning(this, tr("Run Performance Script"),
                                 script.steps.isEmpty() && script.errors.isEmpty() ? tr("The script has no steps.") : script.errors.join(u'\n'));
            return;
        }
        auto* runner = new PerfRunner(this, {[this](const QString& file) { return openFile(file); }, [this] { return currentEditor(); }, projectRoot_},
                                      this);
        connect(runner, &PerfRunner::finished, this, [this, runner](const QList<PerfResult>& results) {
            runner->deleteLater();
            showPerformanceReport(PerfRunner::report(results));
        });
        runner->run(script);
    });
    watcher->setFuture(QtConcurrent::run([path] {
        QFile file(path);
        return file.size() <= kMaxScriptBytes && file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }));
}

void MainWindow::showPerformanceReport(const QString& report) {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("performanceReport"));
    dialog->setWindowTitle(tr("Performance Script Results"));
    auto* layout = new QVBoxLayout(dialog);
    auto* text = new QPlainTextEdit(report, dialog);
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole), &QPushButton::clicked, dialog,
            [report] { QApplication::clipboard()->setText(report); });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(buttons);
    dialog->resize(dialog->fontMetrics().averageCharWidth() * kReportWidthChars, dialog->fontMetrics().lineSpacing() * kReportHeightLines);
    dialog->show();
}

}  // namespace je
