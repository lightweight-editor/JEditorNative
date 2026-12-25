#include "core/GitWorker.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QProcessEnvironment>

namespace je {

namespace {

// 輪詢間隔決定取消多快生效；讀取逾時避免卡住的 git（例如網路磁碟）永遠佔住讀取通道。
// The poll interval bounds how fast cancellation lands; the read timeout keeps a stuck git (a network
// drive, say) from holding the read lane forever.
constexpr int kPollMs = 100;
constexpr qint64 kReadTimeoutMs = 90000;

}  // namespace

GitOutput runGitWorker(const GitContext& context, const QStringList& arguments, const QByteArray& input, int maxBytes) {
    if (context.cancelled && context.cancelled->load()) {
        return {};
    }
    QProcess process;
    process.setWorkingDirectory(context.root);
    // 在 Linux 與 macOS 上，啟動程式會改寫這份環境裡的快取而不上鎖；同一個 context 會同時用在幾條執行緒上，所以每次用自己的一份
    // On Linux and macOS, starting a program writes to a cache inside the environment without a lock. One context is used by several
    // threads at once, so every start gets a copy of its own.
    QProcessEnvironment environment;
    environment.insert(context.environment);
    process.setProcessEnvironment(environment);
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
        process.waitForFinished(kPollMs);
        output += process.readAllStandardOutput();
        error += process.readAllStandardError();
        if (readOnly && ((context.cancelled && context.cancelled->load()) || timer.hasExpired(kReadTimeoutMs))) {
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
    // submodule 只看換了提交沒有：裡面沒提交的修改在這個倉庫裡不能提交
    // A submodule counts only once its commit changed: edits inside it cannot be committed from this repository.
    const auto result = runGitWorker(context, {"status", "--porcelain=v2", "--branch", "--untracked-files=all",
                                               "--ignore-submodules=dirty", "-z"});
    if (!result.ok) {
        return {{}, GitOperation::None, result.error.isEmpty()
            ? QCoreApplication::translate("GitWorker", "Could not read Git status.") : result.error};
    }
    return {parseGitStatus(result.data), detectGitOperation(context.gitDir), {}};
}

}  // namespace je
