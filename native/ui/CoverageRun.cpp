#include "ui/CoveragePanel.h"

#include "core/BackgroundTasks.h"
#include "core/ConsoleProcess.h"
#include "core/PytestResults.h"
#include "core/RemoteRun.h"
#include "ui/RunPanel.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kMaxReportError = 4096;

struct PreparedCoverage {
    ConsoleDirectory directory;
    QStringList arguments;
    QString error;
};

PreparedCoverage prepareCoverage(ConsoleDirectory directory, const RunCommand& command, const QString& root,
                                 const CaseCoverage& source) {
    if (!source.run || !directory->isValid()) {
        return {directory, command.arguments, {}};
    }
    const auto module = command.arguments.indexOf(QStringLiteral("-m"));
    if (command.remote || !command.nativeArguments.isEmpty() || module < 0
        || command.arguments.value(module + 1) != QStringLiteral("pytest")
        || !testFilesInside(root, command.workingDirectory, {source.node})) {
        return {directory, {}, CoveragePanel::tr("Invalid integration test list")};
    }
    auto invocation = prepareTestInvocation(command.arguments, {source.node}, directory->filePath(QStringLiteral("case.xml")));
    if (!invocation.error.isEmpty()) {
        return {directory, {}, invocation.error};
    }
    // coverage run 接受腳本路徑，沿用 pytest 的根目錄和節點記錄。
    // coverage run takes a script path. Keep the same pytest root and node tracking.
    const auto path = directory->filePath(QStringLiteral("measure.py"));
    QSaveFile script(path);
    const QByteArray bytes = "import sys\nsys.path.insert(0, '')\n" + invocation.arguments.at(module + 1).toUtf8();
    if (!script.open(QIODevice::WriteOnly) || script.write(bytes) != bytes.size() || !script.commit()) {
        return {directory, {}, script.errorString()};
    }
    auto args = command.arguments.mid(0, module);
    args.append(path);
    args.append(invocation.arguments.mid(module + 2));
    return {directory, args, {}};
}

bool matchesRequest(const QString& path, const RunCommand& command, const CaseCoverage& source, int code,
                    const QDateTime& began, const std::atomic_bool& cancel) {
    const auto report = readTestReport(path, cancel, command.workingDirectory);
    if (report.state != TestReport::State::Complete || report.cases.size() != 1 || report.cases.first().nodeId != source.node
        || report.summary.errors || report.summary.skipped || code != report.summary.failed) {
        return false;
    }
    const auto sample = readTestConditions(path, command, began, cancel).value(source.node);
    return !source.config.isEmpty() && sample.configDigest == source.config && !sample.testDigest.isEmpty();
}

}  // namespace

/// 一個組態同時只有一份待處理的結果。每次重新執行都換目錄，舊程序結束也不會覆寫新資料。
/// Only the latest request per configuration can publish. Even reruns use separate directories.
class CoverageRun final : public QObject {
public:
    CoverageRun(CoveragePanel* panel, RunPanel* runs, RunConfig config, RunCommand command, QString root,
                std::function<void()> rerun, CaseCoverage source)
        : QObject(panel), panel_(panel), runs_(runs), config_(std::move(config)), command_(std::move(command)),
          root_(std::move(root)), rerun_(std::move(rerun)), source_(std::move(source)) {}

    ~CoverageRun() override {
        cancel_->store(true);
        if (program_) {
            program_->stop();
        }
    }

    void begin() {
        auto* watcher = new QFutureWatcher<PreparedCoverage>(this);
        BackgroundTasks::instance().watch(watcher, title(), [this] { retire(); });
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
            watcher->deleteLater();
            if (cancel_->load()) {
                return;
            }
            const auto prepared = watcher->result();
            directory_ = prepared.directory;
            if (!prepared.error.isEmpty()) {
                fail(prepared.error);
                return;
            }
            if (!directory_->isValid() || !runs_) {
                fail(directory_->errorString());
                return;
            }
            launch(prepared.arguments);
        });
        watcher->setFuture(createConsoleDirectory(QStringLiteral("coverage")).then(QtFuture::Launch::Async,
            [command = command_, root = root_, source = source_](ConsoleDirectory dir) {
                return prepareCoverage(std::move(dir), command, root, source);
            }));
    }

private:
    QString title() const { return CoveragePanel::tr("Coverage for %1").arg(config_.name); }

    void retire() {
        if (!cancel_->exchange(true)) {
            if (panel_->jobs_.value(config_.name) == this) {
                panel_->jobs_.remove(config_.name);
            }
            deleteLater();
        }
    }

    void fail(const QString& message) {
        retire();
        emit panel_->reportFailed(message.isEmpty() ? CoveragePanel::tr("No coverage data was collected") : message);
    }

    void launch(const QStringList& arguments) {
        const std::function<void()> again = [panel = QPointer<CoveragePanel>(panel_), runs = runs_, generation = panel_->generation_,
                            config = config_, command = command_, root = root_] {
            if (panel && runs && panel->generation_ == generation) {
                panel->run(runs, config, command, root);
            }
        };
        const auto data = directory_->filePath(QStringLiteral(".coverage"));
        began_ = QDateTime::currentDateTimeUtc();
        auto command = command_;
        command.arguments = arguments;
        program_ = runs_->run(config_.name + QStringLiteral(" (coverage)"), withCoverage(config_, command, data),
                              {{}, rerun_ ? rerun_ : again, directory_, source_.run ? title() : QString()});
        if (!program_) {
            retire();
            return;
        }
        // 直接連到這一次的程序，不能只看可能重複的分頁名稱。
        // Observe the exact process. A tab caption can be reused between executions.
        connect(program_, &QObject::destroyed, this, [this] { retire(); });
        connect(program_, &ConsoleProcess::stop, this, [this] { stopped_ = true; });
        connect(program_, &ConsoleProcess::finished, this, [this, data](int code, bool crashed, const QString& error) {
            disconnect(program_, nullptr, this, nullptr);
            program_ = nullptr;
            exitCode_ = code;
            if (crashed || !error.isEmpty() || stopped_) {
                retire();
            } else {
                exportJson(data);
            }
        });
    }

    void exportJson(const QString& data) {
        const auto json = directory_->filePath(QStringLiteral("coverage.json"));
        RunCommand exportCommand = command_;
        exportCommand.arguments = coverageJsonArguments(data, json);
        auto* process = new ConsoleProcess(exportCommand, this, directory_);
        const auto id = BackgroundTasks::instance().start(process, title(), [this] { retire(); });
        connect(process, &ConsoleProcess::received, this, [this](const QList<ConsoleSpan>& spans, bool) {
            for (const auto& span : spans) {
                error_.append(span.text);
            }
            error_ = error_.right(kMaxReportError);
        });
        connect(process, &ConsoleProcess::finished, this, [this, process, id, json](int code, bool crashed, const QString& error) {
            BackgroundTasks::instance().finish(id);
            process->deleteLater();
            if (cancel_->load()) {
                return;
            }
            if (code != 0 || crashed) {
                fail(error.isEmpty() ? error_.trimmed() : error);
            } else {
                read(json);
            }
        });
    }

    void read(const QString& json) {
        auto* watcher = new QFutureWatcher<CoverageSnapshot>(this);
        BackgroundTasks::instance().watch(watcher, title(), [this] { retire(); });
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
            if (cancel_->load()) {
                return;
            }
            auto snapshot = watcher->future().takeResult();
            if (snapshot.state == CoverageSnapshot::State::TooLarge) {
                fail(CoveragePanel::tr("Coverage report exceeds the preview limit"));
            } else if (snapshot.state != CoverageSnapshot::State::Ready) {
                fail({});
            } else {
                retire();
                snapshot.measured = began_;
                snapshot.source = source_;
                panel_->publish(config_.name, std::move(snapshot));
            }
        });
        // 最後一個讀取者結束前不能清掉暫存檔 / Keep the files alive until the last reader returns.
        std::function<QString(const QString&)> toLocal;
        if (command_.remote) {
            toLocal = [command = command_](const QString& path) { return localOutputPath(command, path); };
        }
        watcher->setFuture(QtConcurrent::run([dir = directory_, json, command = command_, code = exitCode_, began = began_,
                                               root = root_, cancel = cancel_, source = source_, toLocal] {
            if (source.run && !matchesRequest(dir->filePath(QStringLiteral("case.xml")), command, source, code, began, *cancel)) {
                return CoverageSnapshot{};
            }
            return readCoverageSnapshot(json, command.workingDirectory, root, *cancel, toLocal);
        }));
    }

    CoveragePanel* panel_;
    QPointer<RunPanel> runs_;
    RunConfig config_;
    RunCommand command_;
    QString root_;
    std::function<void()> rerun_;
    CaseCoverage source_;
    int exitCode_ = -1;
    bool stopped_ = false;
    QString error_;
    QDateTime began_;
    ConsoleDirectory directory_;
    QPointer<ConsoleProcess> program_;
    std::shared_ptr<std::atomic_bool> cancel_ = std::make_shared<std::atomic_bool>(false);
};

CoveragePanel::~CoveragePanel() {
    qDeleteAll(jobs_);
}

void CoveragePanel::run(RunPanel* runs, const RunConfig& config, const RunCommand& command, const QString& projectRoot,
                        std::function<void()> rerun, CaseCoverage source) {
    RunConfig selected = config;
    if (selected.name.isEmpty()) {
        selected.name = QFileInfo(config.target.isEmpty() ? command.program : config.target).fileName();
    }
    delete jobs_.take(selected.name);
    auto* job = new CoverageRun(this, runs, selected, command, projectRoot, std::move(rerun), std::move(source));
    jobs_.insert(selected.name, job);
    job->begin();
}

void CoveragePanel::cancelRuns() {
    ++generation_;
    qDeleteAll(jobs_);
    jobs_.clear();
}

}  // namespace je
