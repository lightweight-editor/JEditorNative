// MainWindow 的效能腳本（對應 JetBrains 的 Performance Testing 外掛）：說明 › 執行效能腳本，每一步量時間與記憶體。
// The performance script part of MainWindow (the counterpart of JetBrains' Performance Testing plugin): Help › Run
// Performance Script times each step and records memory.

#include "ui/MainWindow.h"

#include "core/PerfScript.h"
#include "ui/CodeEditor.h"
#include "ui/PerfRunner.h"
#include "ui/ReviewPanel.h"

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
#include <QSaveFile>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr qint64 kMaxScriptBytes = 1024 * 1024;
constexpr int kReportWidthChars = 100;
constexpr int kReportHeightLines = 25;

QString readScript(const QString& path) {
    QFile file(path);
    return file.size() <= kMaxScriptBytes && file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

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
        connect(startPerformanceScript(script), &PerfRunner::finished, this, [this](const QList<PerfResult>& results) {
            showPerformanceReport(PerfRunner::report(results));
        });
    });
    watcher->setFuture(QtConcurrent::run(&readScript, path));
}

PerfRunner* MainWindow::startPerformanceScript(const PerfScript& script) {
    auto* runner = new PerfRunner(this, {[this](const QString& file) { return openFile(file); }, [this] { return currentEditor(); }, projectRoot_,
                                          [this] { return review_ != nullptr && review_->hasShownDifference(); }},
                                  this);
    connect(runner, &PerfRunner::finished, runner, &QObject::deleteLater);
    runner->run(script);
    return runner;
}

void MainWindow::runPerformanceScriptAndExit(const QString& script, const QString& report) {
    // 無人值守，直接讀檔即可 / Unattended, so reading the file right here is fine.
    const PerfScript parsed = parsePerfScript(readScript(script));
    if (!parsed.errors.isEmpty() || parsed.steps.isEmpty()) {
        QCoreApplication::exit(1);
        return;
    }
    connect(startPerformanceScript(parsed), &PerfRunner::finished, this, [report](const QList<PerfResult>& results) {
        QSaveFile file(report);
        const QByteArray json = PerfRunner::jsonReport(results);
        const bool written = file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
        // exit() 而不是 quit()，理由同 JEDITOR_EXIT_AFTER_MS / exit() rather than quit(), as for JEDITOR_EXIT_AFTER_MS.
        QCoreApplication::exit(written ? 0 : 1);
    });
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
