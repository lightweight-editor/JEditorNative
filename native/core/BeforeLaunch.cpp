#include "core/BeforeLaunch.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QProcess>

#include <algorithm>

namespace je {

namespace {

// 菱形相依會重複展開，所以限制總步數，避免設定錯誤時展開成指數級的清單。
// Diamond dependencies expand repeatedly, so the total is capped and a mistake cannot explode.
constexpr qsizetype kMaxSteps = 64;

const QString kArrow = QStringLiteral(" → ");

QString tr(const char* text) {
    return BeforeLaunchChain::tr(text);
}

const RunConfig* findConfig(const QList<RunConfig>& configs, const QString& name) {
    const auto it = std::find_if(configs.cbegin(), configs.cend(), [&name](const RunConfig& c) { return c.name == name; });
    return it == configs.cend() ? nullptr : &*it;
}

struct Planner {
    const QList<RunConfig>* configs;
    QStringList stack;
    BeforeLaunchPlan plan;

    bool expand(const RunConfig& config) {
        stack.append(config.name);
        for (const BeforeLaunchTask& task : config.beforeLaunch) {
            // 祖先仍在等待加入清單，也要佔一個步驟。 / Each pending parent also occupies a step.
            if (plan.steps.size() + stack.size() > kMaxSteps) {
                plan.error = tr("Before launch: more than %1 steps; check the Run Another Configuration tasks.").arg(kMaxSteps);
                return false;
            }
            if (task.kind == BeforeLaunchTask::Kind::ExternalCommand) {
                plan.steps.append(LaunchStep{LaunchStep::Kind::Command, {}, task, config.name});
                continue;
            }
            if (const qsizetype at = stack.indexOf(task.configuration); at >= 0) {
                const QStringList cycle = stack.mid(at) << task.configuration;
                plan.error = tr("Before launch: configurations wait on each other: %1").arg(cycle.join(kArrow));
                return false;
            }
            const RunConfig* target = findConfig(*configs, task.configuration);
            if (target == nullptr) {
                plan.error = tr("Before launch: there is no run configuration named \"%1\".").arg(task.configuration);
                return false;
            }
            if (!expand(*target)) {
                return false;
            }
            plan.steps.append(LaunchStep{LaunchStep::Kind::Configuration, *target, {}, config.name});
        }
        stack.removeLast();
        return true;
    }
};

// 深度優先走訪「先跑」的關係；回傳碰到的第一個循環 / Depth-first over the "runs first" edges; the first cycle met.
struct CycleFinder {
    QHash<QString, QStringList> edges;
    QHash<QString, bool> finished;
    QStringList path;

    QStringList visit(const QString& name) {
        if (const qsizetype at = path.indexOf(name); at >= 0) {
            return path.mid(at) << name;
        }
        if (finished.contains(name)) {
            return {};
        }
        path.append(name);
        for (const QString& next : edges.value(name)) {
            if (QStringList cycle = visit(next); !cycle.isEmpty()) {
                return cycle;
            }
        }
        path.removeLast();
        finished.insert(name, true);
        return {};
    }
};

}  // namespace

BeforeLaunchPlan planBeforeLaunch(const RunConfig& config, const QList<RunConfig>& configs) {
    Planner planner{&configs, {}, {}};
    if (!planner.expand(config)) {
        planner.plan.steps.clear();
    }
    return planner.plan;
}

QStringList beforeLaunchCycle(const QList<RunConfig>& configs) {
    CycleFinder finder;
    for (const RunConfig& config : configs) {
        for (const BeforeLaunchTask& task : config.beforeLaunch) {
            if (task.kind == BeforeLaunchTask::Kind::RunConfiguration) {
                finder.edges[config.name].append(task.configuration);
            }
        }
    }
    for (const RunConfig& config : configs) {
        if (QStringList cycle = finder.visit(config.name); !cycle.isEmpty()) {
            return cycle;
        }
    }
    return {};
}

RunCommand externalCommand(const BeforeLaunchTask& task, const QString& projectRoot, const QProcessEnvironment& base,
                           QString* error) {
    const auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return RunCommand{};
    };
    const QString program = task.program.trimmed();
    if (program.isEmpty()) {
        return fail(tr("Before launch: external tool \"%1\" has no program; set one in Run/Debug Configurations.")
                        .arg(task.name));
    }
    // cmd 與批次檔會重新解讀參數裡的特殊字元，等於經過 shell。
    // cmd and batch files reinterpret argument metacharacters, which amounts to a shell.
    const QFileInfo info(program);
    const QString suffix = info.suffix().toLower();
    if (info.completeBaseName().compare(QStringLiteral("cmd"), Qt::CaseInsensitive) == 0
        || suffix == QStringLiteral("cmd") || suffix == QStringLiteral("bat")) {
        return fail(tr("Before launch: cmd and batch files are not run; choose the program itself."));
    }
    RunCommand command;
    command.program = program;
    command.arguments = QProcess::splitCommand(task.arguments);
    const QString folder = task.workingDirectory.trimmed();
    if (folder.isEmpty()) {
        command.workingDirectory = projectRoot;
    } else if (QDir::isAbsolutePath(folder) || projectRoot.isEmpty()) {
        command.workingDirectory = folder;
    } else {
        command.workingDirectory = QDir::cleanPath(QDir(projectRoot).filePath(folder));
    }
    command.environment = base;
    return command;
}

QString describeBeforeLaunchTask(const BeforeLaunchTask& task) {
    if (task.kind == BeforeLaunchTask::Kind::RunConfiguration) {
        return tr("Run \"%1\"").arg(task.configuration);
    }
    const QString command = (task.program + u' ' + task.arguments).trimmed();
    if (!task.name.isEmpty()) {
        return command.isEmpty() ? tr("External tool \"%1\" (no program set)").arg(task.name)
                                 : tr("External tool \"%1\": %2").arg(task.name, command);
    }
    return tr("Run %1").arg(command);
}

BeforeLaunchChain::BeforeLaunchChain(QList<LaunchStep> steps, QString projectRoot, QObject* parent)
    : QObject(parent), steps_(std::move(steps)), projectRoot_(std::move(projectRoot)) {}

void BeforeLaunchChain::start() {
    if (started_) {
        return;
    }
    started_ = true;
    next();
}

void BeforeLaunchChain::next() {
    if (done_) {
        return;
    }
    if (++index_ >= steps_.size()) {
        finish(true, {});
        return;
    }
    const LaunchStep& step = steps_.at(index_);
    if (step.kind == LaunchStep::Kind::Command) {
        QString error;
        const RunCommand command = externalCommand(step.task, projectRoot_, QProcessEnvironment::systemEnvironment(), &error);
        if (command.program.isEmpty()) {
            finish(false, error);
        } else {
            launchStep(command);
        }
        return;
    }
    if (!prepare_) {
        finish(false, tr("Before launch: \"%1\" could not be prepared; the launch is cancelled.").arg(stepTitle()));
        return;
    }
    // 準備在背景進行；回來時整串可能已被取消或刪除 / Preparation runs in the background; the chain may be gone by then.
    const QPointer<BeforeLaunchChain> self(this);
    const qsizetype index = index_;
    prepare_(step.config, [self, index](RunCommand command) {
        if (!self || self->done_ || self->index_ != index) {
            return;
        }
        if (command.program.isEmpty()) {
            self->finish(false, BeforeLaunchChain::tr("Before launch: \"%1\" could not be prepared; the launch is cancelled.")
                                    .arg(self->stepTitle()));
        } else {
            self->launchStep(command);
        }
    });
}

void BeforeLaunchChain::launchStep(const RunCommand& command) {
    ConsoleProcess* process = nullptr;
    if (launch_) {
        process = launch_(steps_.at(index_), command);
    } else {
        process = new ConsoleProcess(command, this);
        connect(process, &ConsoleProcess::finished, process, &QObject::deleteLater);
    }
    if (process == nullptr) {
        finish(false, tr("Before launch: could not start %1.").arg(stepTitle()));
        return;
    }
    process_ = process;
    connect(process, &ConsoleProcess::finished, this, &BeforeLaunchChain::onProcessFinished);
    // 分頁再執行同一設定時會直接刪掉舊程序，不會發出 finished。
    // Rerunning a tab deletes its old process outright, without finished.
    connect(process, &QObject::destroyed, this, [this] {
        process_ = nullptr;
        finish(false, tr("Before launch: %1 was stopped; the launch is cancelled.").arg(stepTitle()));
    });
}

void BeforeLaunchChain::onProcessFinished(int exitCode, bool crashed, const QString& launchError) {
    release();
    if (done_) {
        return;
    }
    const QString title = stepTitle();
    if (!launchError.isEmpty()) {
        finish(false, tr("Before launch: could not start %1: %2").arg(title, launchError));
    } else if (crashed) {
        finish(false, tr("Before launch: %1 was stopped; the launch is cancelled.").arg(title));
    } else if (exitCode != 0) {
        finish(false, tr("Before launch: %1 failed with exit code %2; the launch is cancelled.").arg(title).arg(exitCode));
    } else {
        next();
    }
}

void BeforeLaunchChain::release() {
    if (ConsoleProcess* process = process_) {
        disconnect(process, nullptr, this, nullptr);
    }
    process_ = nullptr;
}

void BeforeLaunchChain::cancel() {
    if (done_) {
        return;
    }
    ConsoleProcess* process = process_;
    release();
    if (process) {
        emit process->stop();
    }
    finish(false, tr("Before launch cancelled."));
}

void BeforeLaunchChain::finish(bool succeeded, const QString& message) {
    if (done_) {
        return;
    }
    done_ = true;
    emit finished(succeeded, message);
}

QString BeforeLaunchChain::stepTitle() const {
    if (index_ < 0 || index_ >= steps_.size()) {
        return {};
    }
    const LaunchStep& step = steps_.at(index_);
    if (step.kind == LaunchStep::Kind::Configuration) {
        return QStringLiteral("\"%1\"").arg(step.config.name);
    }
    const QString name = step.task.name.isEmpty() ? QFileInfo(step.task.program).fileName() : step.task.name;
    return QStringLiteral("\"%1\"").arg(name);
}

}  // namespace je
