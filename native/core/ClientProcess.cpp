#include "core/ClientProcess.h"

#include <QDeadlineTimer>
#include <QEventLoop>
#include <QProcess>
#include <QTimer>

namespace je {

namespace {

constexpr int kCancelIntervalMs = 40;
constexpr qsizetype kMaxErrorBytes = 8 * 1024;

}  // namespace

ClientReply runClient(const RunCommand& command, const QByteArray& input, const ClientLimits& limits,
                      const std::function<bool()>& canceled) {
    ClientReply reply;
    bool stopped = false;
    bool tooLarge = false;
    QEventLoop loop;
    QTimer timer;
    const QDeadlineTimer deadline(limits.timeoutMs);
    QProcess process;
    process.setWorkingDirectory(command.workingDirectory);
    process.setProcessEnvironment(command.environment);
    const auto collect = [&] {
        reply.output += process.readAllStandardOutput();
        reply.errors = (reply.errors + process.readAllStandardError()).right(kMaxErrorBytes);
        if (reply.output.size() > limits.outputBytes && !tooLarge) {
            tooLarge = true;
            process.kill();
        }
    };
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &loop, collect);
    QObject::connect(&process, &QProcess::readyReadStandardError, &loop, collect);
    QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            loop.quit();
        }
    });
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (!stopped && (canceled() || deadline.hasExpired())) {
            stopped = true;
            process.kill();
        }
    });
    timer.start(kCancelIntervalMs);
    process.start(command.program, command.arguments);
    if (process.state() != QProcess::NotRunning) {
        process.write(input);
        process.closeWriteChannel();
        loop.exec();
    }
    collect();
    if (tooLarge) {
        reply.output.clear();
        reply.end = ClientReply::End::TooLarge;
    } else if (stopped) {
        reply.end = ClientReply::End::Stopped;
    } else if (process.error() != QProcess::FailedToStart && process.exitStatus() == QProcess::NormalExit) {
        reply.end = ClientReply::End::Exited;
        reply.code = process.exitCode();
    }
    return reply;
}

}  // namespace je
