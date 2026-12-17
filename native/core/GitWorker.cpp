#include "core/GitWorker.h"

#include <QCoreApplication>
#include <QProcess>
#include <QElapsedTimer>

namespace je {

GitOutput runGitWorker(const GitContext& context, const QStringList& arguments, const QByteArray& input, int maxBytes) {
    if (context.cancelled && context.cancelled->load()) {
        return {};
    }
    QProcess process;
    process.setWorkingDirectory(context.root);
    process.setProcessEnvironment(context.environment);
    process.start(context.executable, arguments);
    if (!input.isEmpty()) {
        process.write(input);
    }
    process.closeWriteChannel();
    QElapsedTimer timer;
    timer.start();
    const bool readOnly = context.environment.value("GIT_OPTIONAL_LOCKS") == QStringLiteral("0");
    QByteArray output;
    QByteArray error;
    do {
        process.waitForFinished(100);
        output += process.readAllStandardOutput();
        error += process.readAllStandardError();
        if (readOnly && ((context.cancelled && context.cancelled->load()) || timer.hasExpired(90000))) {
            process.kill();
            process.waitForFinished();
            return {false, {}, QCoreApplication::translate("GitWorker", "Git read cancelled or timed out.")};
        }
        if (output.size() + error.size() > maxBytes) {
            process.kill();
            process.waitForFinished();
            return {false, {}, QCoreApplication::translate("GitWorker", "Git output is too large to process safely.")};
        }
    } while (process.state() != QProcess::NotRunning);
    if (process.error() == QProcess::FailedToStart || process.exitStatus() != QProcess::NormalExit) {
        return {false, {}, process.errorString()};
    }
    const bool ok = process.exitCode() == 0;
    if (!ok && error.isEmpty()) {
        error = output;
    }
    return {ok, output, QString::fromUtf8(error).trimmed()};
}

GitSnapshot readGitSnapshot(const GitContext& context) {
    const auto result = runGitWorker(context, {"status", "--porcelain=v2", "--branch", "--untracked-files=all", "-z"});
    if (!result.ok) {
        return {{}, GitOperation::None, result.error.isEmpty()
            ? QCoreApplication::translate("GitWorker", "Could not read Git status.") : result.error};
    }
    return {parseGitStatus(result.data), detectGitOperation(context.gitDir), {}};
}

}  // namespace je
