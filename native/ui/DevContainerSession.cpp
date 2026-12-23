#include "ui/DevContainerSession.h"

#include "core/ConsoleProcess.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/DockerPanel.h"
#include "ui/RunPanel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QThreadPool>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr qsizetype kMaxOutputBytes = 4 * 1024 * 1024;
constexpr int kAskTimeoutMs = 30 * 1000;
constexpr qsizetype kMaxReasonChars = 600;
// 建立時要跑的指令都成功後，在容器裡留下這個檔案；沒有它就再跑一次
// Left in the container once every creation command succeeded; without it they run again.
constexpr char kReadyFile[] = "/var/tmp/.jeditor-ready";
constexpr char kStopSeconds[] = "5";

QThreadPool* filePool() {
    static QThreadPool* const pool = createWorkerPool(1);
    return pool;
}

// 官方的 devcontainer 指令。Windows 的 npm 只裝批次檔，所以直接用 node 執行它的進入點。
// The official devcontainer command. On Windows npm installs only a batch file, so its entry point runs through node.
QStringList findCli(const QProcessEnvironment& environment, const QString& project) {
    if (const QString program = trustedClient(QStringLiteral("devcontainer"), environment, project); !program.isEmpty()) {
        return {program};
    }
#ifdef Q_OS_WIN
    const QString node = trustedClient(QStringLiteral("node"), environment, project);
    const QString inside = QDir::fromNativeSeparators(project) + u'/';
    for (const QString& folder : environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        const QString entry = QDir(folder).filePath(QStringLiteral("node_modules/@devcontainers/cli/devcontainer.js"));
        if (!node.isEmpty() && QDir::isAbsolutePath(folder) && QFileInfo(entry).isFile()
            && !QFileInfo(entry).canonicalFilePath().startsWith(inside, Qt::CaseInsensitive)) {
            return {node, entry};
        }
    }
#endif
    return {};
}

}  // namespace

struct DevContainerSession::Found {
    QString project;
    QStringList files;
    QString engine;
    QStringList cli;
};

DevContainerSession::DevContainerSession(RunPanel* run, QWidget* window)
    : QObject(window), run_(run), window_(window) {}

void DevContainerSession::open(const QString& project, bool rebuild) {
    if (opening_) {
        emit message(tr("The Dev Container is already being opened. See the Run window."));
        return;
    }
    if (host_ && !rebuild) {
        emit message(tr("The project is already open in its Dev Container."));
        return;
    }
    ++generation_;
    opening_ = true;
    shown_ = false;
    if (host_) {
        host_.reset();
        emit changed();
    }
    locate(project, rebuild);
}

void DevContainerSession::close() {
    ++generation_;
    opening_ = false;
    if (!host_) {
        return;
    }
    host_.reset();
    languageServer_ = false;
    if (config_.stopOnExit) {
        // 不等它停完：關閉視窗不該被 Docker 拖住 / Do not wait for it to stop: Docker must not hold up closing the window.
        const RunCommand command = engineCommand(
            config_.composeFiles.isEmpty() || config_.features
                ? QStringList{QStringLiteral("stop"), QStringLiteral("-t"), QLatin1String(kStopSeconds), state_.id}
                : QStringList{QStringLiteral("compose"), QStringLiteral("-p"), devContainerComposeProject(config_), QStringLiteral("stop")});
        QProcess process;
        process.setProgram(command.program);
        process.setArguments(command.arguments);
        process.setWorkingDirectory(command.workingDirectory);
        process.setProcessEnvironment(command.environment);
        process.setStandardOutputFile(QProcess::nullDevice());
        process.setStandardErrorFile(QProcess::nullDevice());
        process.startDetached();
    }
    emit changed();
}

void DevContainerSession::fail(const QString& text) {
    ++generation_;
    opening_ = false;
    emit message(tr("The Dev Container was not opened"));
    auto* box = new QMessageBox(QMessageBox::Warning, tr("Dev Container"), text, QMessageBox::Ok, window_);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void DevContainerSession::locate(const QString& project, bool rebuild) {
    auto* watcher = new QFutureWatcher<Found>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, rebuild, generation = generation_] {
        watcher->deleteLater();
        if (generation == generation_) {
            choose(watcher->result(), rebuild);
        }
    });
    watcher->setFuture(QtConcurrent::run(filePool(), [project] {
        const QProcessEnvironment environment = localContainerEnvironment();
        const ContainerEngine choice = containerEngineFromKey(openSettings()->value(QLatin1String(kContainerEngineKey)).toString());
        return Found{project, findDevContainers(project), containerClient(choice, environment, project), findCli(environment, project)};
    }));
}

void DevContainerSession::choose(const Found& found, bool rebuild) {
    engine_ = found.engine;
    cli_ = found.cli;
    if (found.files.isEmpty()) {
        fail(tr("This project has no .devcontainer/devcontainer.json."));
    } else if (engine_.isEmpty()) {
        fail(tr("Install Docker or Podman first. A Dev Container needs one of them."));
    } else if (found.files.size() == 1) {
        load(found.project, found.files.first(), rebuild);
    } else {
        QStringList names;
        for (const QString& file : found.files) {
            names.append(QDir(found.project).relativeFilePath(file));
        }
        auto* dialog = new QInputDialog(window_);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("Dev Container"));
        dialog->setLabelText(tr("Configuration:"));
        dialog->setComboBoxItems(names);
        connect(dialog, &QDialog::finished, this, [this, dialog, found, names, rebuild, generation = generation_](int result) {
            if (generation != generation_) {
                return;
            }
            if (result == QDialog::Accepted) {
                load(found.project, found.files.value(names.indexOf(dialog->textValue())), rebuild);
            } else {
                opening_ = false;
            }
        });
        dialog->open();
    }
}

void DevContainerSession::load(const QString& project, const QString& file, bool rebuild) {
    auto* watcher = new QFutureWatcher<DevContainerConfig>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, rebuild, generation = generation_] {
        watcher->deleteLater();
        if (generation != generation_) {
            return;
        }
        config_ = watcher->result();
        if (!config_.error.isEmpty()) {
            fail(config_.error);
        } else if (config_.features && cli_.isEmpty()) {
            fail(tr("This configuration uses Dev Container Features, which need the official devcontainer command. Install it with "
                    "\"npm install -g @devcontainers/cli\", then try again."));
        } else {
            lookUp(rebuild);
        }
    });
    watcher->setFuture(QtConcurrent::run(filePool(), [project, file] {
        return readDevContainer(project, file, QProcessEnvironment::systemEnvironment());
    }));
}

RunCommand DevContainerSession::engineCommand(const QStringList& arguments) const {
    RunCommand command;
    command.program = engine_;
    command.arguments = containerBaseArguments(containerEngineForProgram(engine_)) + arguments;
    // 不在專案資料夾啟動，免得執行到裡面的同名程式 / Not started in the project folder, where a program of the same name may lie.
    command.workingDirectory = QFileInfo(engine_).absolutePath();
    command.environment = localContainerEnvironment();
    return command;
}

RunCommand DevContainerSession::insideCommand(const QStringList& inside) const {
    const RemoteHost host = devContainerHost(config_, state_);
    RunCommand command = engineCommand({});
    const QStringList options = containerHostOptions(host, command.environment)
                                + QStringList{QStringLiteral("-w"), host.root};
    command.arguments = containerExecArguments(containerEngineForProgram(engine_), host.address, options) + inside;
    return command;
}

QStringList DevContainerSession::terminalCommand(QProcessEnvironment& environment) const {
    if (!host_) {
        return {};
    }
    const RunCommand command = insideCommand({QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                              QStringLiteral("if command -v bash >/dev/null; then exec bash -l; fi; exec sh -l")});
    environment = command.environment;
    QStringList arguments = command.arguments;
    arguments.insert(arguments.indexOf(QStringLiteral("-i")) + 1, QStringLiteral("-t"));
    return QStringList{command.program} + arguments;
}

void DevContainerSession::ask(const QStringList& arguments, bool jsonOnly, Output done) {
    const RunCommand command = engineCommand(arguments);
    auto* runner = new DockerRunner(this);
    runner->setWorkingDirectory(command.workingDirectory);
    runner->setEnvironment(command.environment);
    runner->run({command.program}, command.arguments, kMaxOutputBytes, kAskTimeoutMs, jsonOnly,
                [this, runner, generation = generation_, done = std::move(done)](bool ok, const QByteArray& output) {
        runner->deleteLater();
        if (generation == generation_) {
            done(ok, output);
        }
    });
}

void DevContainerSession::inspect(Next next) {
    ask(devContainerListArguments(config_), false, [this, next = std::move(next)](bool ok, const QByteArray& output) {
        if (!ok) {
            fail(tr("%1 did not answer. Start it, then try again.\n\n%2")
                     .arg(containerEngineDisplayName(containerEngineForProgram(engine_)),
                          QString::fromUtf8(output).trimmed().right(kMaxReasonChars)));
            return;
        }
        containers_ = parseContainerIds(output);
        state_ = {};
        if (containers_.isEmpty()) {
            next();
            return;
        }
        ask({QStringLiteral("inspect"), containers_.first()}, true, [this, next](bool read, const QByteArray& json) {
            const auto state = read ? parseDevContainerState(json) : std::nullopt;
            if (!state) {
                fail(tr("The state of the container could not be read."));
                return;
            }
            state_ = *state;
            next();
        });
    });
}

void DevContainerSession::lookUp(bool rebuild) {
    inspect([this, rebuild] { decide(rebuild); });
}

void DevContainerSession::decide(bool rebuild) {
    if (state_.id.isEmpty()) {
        confirmCreate(false);
    } else if (rebuild) {
        confirmCreate(true);
    } else if (state_.fingerprint != config_.fingerprint) {
        confirmChanged();
    } else {
        start();
    }
}

void DevContainerSession::confirmCreate(bool replaces) {
    QStringList text{tr("Create the Dev Container \"%1\"? Only do this for a project that you trust.").arg(config_.name)};
    if (replaces) {
        text.append(tr("The existing container is deleted first. Your project files stay, but anything installed or stored only in "
                       "the container is lost."));
    }
    auto* box = new QMessageBox(QMessageBox::Question, tr("Dev Container"), text.join(QStringLiteral("\n\n")), QMessageBox::Cancel, window_);
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setInformativeText(devContainerSummary(config_).join(u'\n'));
    auto* accept = box->addButton(replaces ? tr("Delete and Rebuild") : tr("Create"), QMessageBox::AcceptRole);
    accept->setObjectName(QStringLiteral("devContainerCreate"));
    connect(box, &QDialog::finished, this, [this, box, accept, generation = generation_] {
        if (generation != generation_) {
            return;
        }
        if (box->clickedButton() == accept) {
            create();
        } else {
            opening_ = false;
        }
    });
    box->open();
}

void DevContainerSession::confirmChanged() {
    auto* box = new QMessageBox(QMessageBox::Question, tr("Dev Container"),
                                tr("The configuration changed after this container was created."), QMessageBox::Cancel, window_);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* rebuild = box->addButton(tr("Rebuild…"), QMessageBox::AcceptRole);
    auto* keep = box->addButton(tr("Use the Existing Container"), QMessageBox::RejectRole);
    connect(box, &QDialog::finished, this, [this, box, rebuild, keep, generation = generation_] {
        if (generation != generation_) {
            return;
        }
        if (box->clickedButton() == rebuild) {
            confirmCreate(true);
        } else if (box->clickedButton() == keep) {
            start();
        } else {
            opening_ = false;
        }
    });
    box->open();
}

void DevContainerSession::create() {
    // 只刪除帶有這個專案標籤的容器，也就是編輯器自己建立的 / Only containers with this project's label go: the editor's own.
    if (containers_.isEmpty()) {
        createSteps();
        return;
    }
    runSteps({engineCommand(QStringList{QStringLiteral("rm"), QStringLiteral("-f")} + containers_)}, [this] { createSteps(); });
}

void DevContainerSession::createSteps() {
    QList<RunCommand> steps;
    if (config_.features) {
        steps.append(cliCommand());
    } else if (!config_.composeFiles.isEmpty()) {
        steps.append(composeCommand(true));
    } else {
        if (!config_.dockerfile.isEmpty()) {
            RunCommand build = engineCommand({});
            build.arguments += devContainerBuildArguments(config_, build.environment);
            steps.append(build);
        }
        RunCommand run = engineCommand({});
        run.arguments += devContainerRunArguments(config_, run.environment);
        steps.append(run);
    }
    runSteps(steps, [this] { inspect([this] { entered(false); }); });
}

RunCommand DevContainerSession::cliCommand() const {
    RunCommand command = engineCommand({});
    command.program = cli_.first();
    command.arguments = cli_.mid(1) + devContainerCliArguments(config_, engine_);
    command.workingDirectory = QFileInfo(command.program).absolutePath();
    return command;
}

RunCommand DevContainerSession::composeCommand(bool build) {
    RunCommand command = engineCommand({});
    const QString path = QDir(configDirectory()).filePath(QStringLiteral("devcontainers/%1.json").arg(config_.id));
    QDir().mkpath(QFileInfo(path).absolutePath());
    // 檔案裡只有變數名稱，值在 environment / The file holds variable names only; the values are in environment.
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(devContainerComposeOverride(config_, command.environment));
        file.commit();
    }
    command.arguments += devContainerComposeArguments(config_, path, build);
    return command;
}

void DevContainerSession::start() {
    const bool wasRunning = state_.running;
    const Next next = [this, wasRunning] { inspect([this, wasRunning] { entered(wasRunning); }); };
    if (config_.features) {
        runSteps({cliCommand()}, next);
    } else if (!config_.composeFiles.isEmpty()) {
        runSteps({composeCommand(false)}, next);
    } else if (!wasRunning) {
        runSteps({engineCommand({QStringLiteral("start"), state_.id})}, next);
    } else {
        entered(true);
    }
}

void DevContainerSession::entered(bool wasRunning) {
    if (state_.id.isEmpty() || !state_.running) {
        fail(tr("The container stopped right after it started. See the Run window and the Docker tab."));
        return;
    }
    verifyFolder([this, wasRunning] {
        if (config_.features) {
            // devcontainer up 已經跑過設定裡的指令 / devcontainer up already ran the configured commands.
            probe();
            return;
        }
        ask({QStringLiteral("exec"), state_.id, QStringLiteral("cat"), QLatin1String(kReadyFile)}, false,
            [this, wasRunning](bool ready, const QByteArray&) { runCommands(wasRunning, ready); });
    });
}

// 容器裡看到的必須就是開啟的專案，否則執行的會是別的檔案 / The container must see the opened project, or other files would run.
void DevContainerSession::verifyFolder(Next next) {
    const QString inside = config_.workspaceFolder + u'/' + QDir(config_.project).relativeFilePath(config_.file);
    ask({QStringLiteral("exec"), state_.id, QStringLiteral("cat"), inside}, true,
        [this, next = std::move(next)](bool ok, const QByteArray& output) {
        QFile file(config_.file);
        if (!ok || !file.open(QIODevice::ReadOnly) || file.readAll() != output) {
            fail(tr("The project folder was not found at %1 in the container. Check \"workspaceFolder\" and the mounts.")
                     .arg(config_.workspaceFolder));
            return;
        }
        next();
    });
}

void DevContainerSession::runCommands(bool wasRunning, bool ready) {
    const auto inside = [this](const QList<QStringList>& commands) {
        QList<RunCommand> steps;
        for (const QStringList& command : commands) {
            steps.append(insideCommand(command));
        }
        return steps;
    };
    const QList<RunCommand> later = inside(wasRunning && ready ? QList<QStringList>() : config_.startCommands) + inside(config_.attachCommands);
    if (ready) {
        runSteps(later, [this] { probe(); });
        return;
    }
    runSteps(inside(config_.createCommands), [this, later] {
        ask({QStringLiteral("exec"), QStringLiteral("-u"), QStringLiteral("0"), state_.id, QStringLiteral("touch"), QLatin1String(kReadyFile)},
            false, [this, later](bool, const QByteArray&) { runSteps(later, [this] { probe(); }); });
    });
}

void DevContainerSession::probe() {
    const RemoteHost host = devContainerHost(config_, state_);
    auto* watcher = new QFutureWatcher<RemoteResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, host, generation = generation_] {
        watcher->deleteLater();
        if (generation != generation_) {
            return;
        }
        const RemoteResult result = watcher->future().resultCount() > 0 ? watcher->result() : RemoteResult();
        if (!result.error.isEmpty() || result.pythonVersion.isEmpty()) {
            fail(tr("Python did not start in the container (%1).\n\n%2").arg(host.python, result.error));
            return;
        }
        opening_ = false;
        host_ = host;
        languageServer_ = result.languageServer;
        emit message(tr("Working in the Dev Container \"%1\" with Python %2").arg(config_.name, result.pythonVersion));
        emit changed();
    });
    watcher->setFuture(startRemoteRequest({host, RemoteRequest::Action::Probe, {}}));
}

void DevContainerSession::runSteps(QList<RunCommand> steps, Next done) {
    if (steps.isEmpty()) {
        done();
        return;
    }
    const RunCommand step = steps.takeFirst();
    RunOptions options;
    options.keepOutput = shown_;
    // 官方的 devcontainer 指令會把變數的值印出來 / The official devcontainer command prints the variables' values.
    options.hidden = config_.hiddenValues;
    // 單獨重跑其中一步沒有意義，所以重新執行就是重新開啟 / Repeating one step makes no sense, so rerun opens the container again.
    options.rerun = [this, project = config_.project] { open(project, false); };
    if (!shown_) {
        shown_ = true;
        emit message(tr("Opening the Dev Container \"%1\"…").arg(config_.name));
    }
    ConsoleProcess* process = run_->run(tr("Dev Container"), step, std::move(options));
    connect(process, &ConsoleProcess::finished, this,
            [this, steps, done = std::move(done), generation = generation_](int code, bool crashed, const QString& error) {
        if (generation != generation_) {
            return;
        }
        if (crashed) {
            opening_ = false;
            ++generation_;
            emit message(tr("The Dev Container was not opened"));
        } else if (code != 0 || !error.isEmpty()) {
            fail(tr("A step failed, so the Dev Container was not opened. The Run window shows the reason."));
        } else {
            runSteps(steps, done);
        }
    });
}

}  // namespace je
