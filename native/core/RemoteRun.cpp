#include "core/RemoteRun.h"

#include "core/TestRunnerScript.h"

#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QSet>
#include <QThread>
#include <QUuid>

#include <algorithm>

namespace je {

namespace {

constexpr char kRemoteTemporary[] = "/tmp/jeditor-";
constexpr int kProbeIntervalMs = 40;

#ifdef Q_OS_WIN
constexpr auto kPathCase = Qt::CaseInsensitive;
#else
constexpr auto kPathCase = Qt::CaseSensitive;
#endif

// 把文字開頭（或 --option= 之後）的 local 資料夾換成 remote；「檔案::測試[參數]」只轉換檔案那一段的分隔符號。
// Replace the folder local with remote at the start of text or after "--option=". Of "file::test[parameter]" only the
// file part has its separators converted.
QString withFolder(const QString& text, const QString& local, const QString& remote) {
    const qsizetype equals = text.startsWith(u'-') ? text.indexOf(u'=') : -1;
    const QString path = text.mid(equals + 1);
    const QString normalized = QDir::fromNativeSeparators(path.section(QStringLiteral("::"), 0, 0));
    if (local.isEmpty() || !normalized.startsWith(local, kPathCase)
        || (normalized.size() > local.size() && normalized.at(local.size()) != u'/')) {
        return text;
    }
    return text.left(equals + 1) + remote + normalized.mid(local.size()) + path.mid(normalized.size());
}

class RemotePaths {
public:
    RemotePaths(const RemoteHost& host, const QString& directory, const QString& token)
        : host_(host), directory_(QDir::cleanPath(QDir::fromNativeSeparators(directory))),
          scratch_(QLatin1StringView(kRemoteTemporary) + token) {
        if (directory.isEmpty()) {
            directory_.clear();
        }
    }

    QString text(const QString& value) const {
        return withFolder(withFolder(value, directory_, scratch_), host_.project, host_.root);
    }

    // PYTHONPATH 的每一段各自轉換，分隔符號換成 POSIX 的冒號 / Each PYTHONPATH entry is mapped on its own, and the
    // separator becomes POSIX's colon.
    QString searchPath(const QString& value) const {
        QStringList entries;
        for (const QString& entry : value.split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
            entries.append(text(entry));
        }
        return entries.join(u':');
    }

    QString scratchFile(const QString& local) const { return scratch_ + u'/' + QFileInfo(local).fileName(); }

private:
    const RemoteHost& host_;
    QString directory_;
    QString scratch_;
};

// 內嵌的 unittest／doctest 執行器在本機的暫存資料夾，要一起送過去 / The embedded unittest and doctest runner lies in
// the local temporary folder, so it has to travel along.
bool isTestRunner(const RemoteHost& host, const QString& argument) {
    return argument.endsWith(QLatin1StringView(kTestRunnerFileName)) && host.relativeFile(argument).isEmpty()
           && QDir::isAbsolutePath(argument);
}

QStringList mappedArguments(const RunCommand& command, const RemotePaths& paths) {
    QStringList arguments;
    for (const QString& argument : command.arguments) {
        arguments.append(isTestRunner(*command.remote, argument) ? paths.scratchFile(argument) : paths.text(argument));
    }
    return arguments;
}

QMap<QString, QString> mappedEnvironment(const QProcessEnvironment& environment, const RemotePaths& paths) {
    QMap<QString, QString> variables{{QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1")},
                                     {QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8")}};
    for (const QString& name : environment.keys()) {
        const QString value = environment.value(name);
        variables.insert(name, name == QStringLiteral("PYTHONPATH") ? paths.searchPath(value) : paths.text(value));
    }
    return variables;
}

QStringList travellingFiles(const RunCommand& command, const QString& directory) {
    QStringList files;
    if (!directory.isEmpty()) {
        for (const QFileInfo& file : QDir(directory).entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks)) {
            files.append(file.absoluteFilePath());
        }
    }
    std::copy_if(command.arguments.cbegin(), command.arguments.cend(), std::back_inserter(files),
                 [&command](const QString& argument) { return isTestRunner(*command.remote, argument); });
    return files;
}

}  // namespace

RemoteRequest remoteRunRequest(const RunCommand& command, const QString& directory, bool debug) {
    RemoteRequest request;
    request.host = *command.remote;
    request.action = debug ? RemoteRequest::Action::DebugExec : RemoteRequest::Action::Exec;
    RemoteProgram& program = request.program;
    program.files = travellingFiles(command, directory);
    if (!directory.isEmpty() || !program.files.isEmpty()) {
        program.token = QUuid::createUuid().toString(QUuid::Id128);
    }
    const RemotePaths paths(request.host, directory, program.token);
    // 主機的 Python 由轉接程式決定（可能是專案的 .venv）；設定裡另外指定的才照字面執行。
    // The helper picks the host's Python, possibly the project's .venv; only one named by the configuration is literal.
    program.program = command.program == request.host.python ? QString() : command.program;
    program.arguments = mappedArguments(command, paths);
    program.workingDirectory = paths.text(command.workingDirectory);
    program.environment = mappedEnvironment(command.environment, paths);
    program.directory = directory;
    program.forwardedPort = debug ? 0 : command.forwardedPort;
    return request;
}

RemoteRequest remoteCollectRequest(const RemoteRequest& request) {
    RemoteRequest collect;
    collect.host = request.host;
    collect.action = RemoteRequest::Action::Collect;
    collect.program.token = request.program.token;
    collect.program.directory = request.program.directory;
    // 送過去的檔案不必再取回 / Files that were sent need not come back.
    for (const QString& file : request.program.files) {
        collect.program.files.append(QFileInfo(file).fileName());
    }
    return collect;
}

QString remoteDisplayText(const RunCommand& command, const QString& directory) {
    const RemotePaths paths(*command.remote, directory, QStringLiteral("…"));
    return command.remote->destination() + QStringLiteral("   ") + command.program + u' '
           + mappedArguments(command, paths).join(u' ');
}

QString localOutputPath(const RunCommand& command, const QString& path) {
    if (!command.remote) {
        return path;
    }
    if (path == command.remote->root) {
        return command.remote->project;
    }
    const QString local = path.startsWith(command.remote->root + u'/') ? command.remote->localPath(path) : QString();
    return local.isEmpty() ? path : local;
}

bool remoteHasPytest(const RemoteHost& host, const std::atomic_bool& cancel, QString* error) {
    static QMutex lock;
    static QSet<QString> known;
    const QString key = host.destination() + u'\n' + host.root + u'\n' + host.python;
    {
        QMutexLocker locker(&lock);
        if (known.contains(key)) {
            return true;
        }
    }
    auto future = startRemoteRequest({host, RemoteRequest::Action::Probe, {}});
    while (!future.isFinished()) {
        if (cancel.load()) {
            future.cancel();
            return false;
        }
        QThread::msleep(kProbeIntervalMs);
    }
    const RemoteResult result = future.resultCount() > 0 ? future.result() : RemoteResult{};
    *error = result.error;
    if (result.pytest) {
        QMutexLocker locker(&lock);
        known.insert(key);
    }
    return result.pytest;
}

}  // namespace je
