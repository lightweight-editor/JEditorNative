#include "core/WslAgents.h"

#include "core/AgentSessions.h"
#include "core/RunningAgents.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <optional>

namespace je {

namespace {

constexpr int kAnswerMs = 5000;
constexpr int kSlackMs = 5000;
constexpr qsizetype kMaxOutput = 4 * 1024 * 1024;
// Linux 給一般程式看的時間一律是每秒 100 格 / Linux always shows programs 100 ticks per second.
constexpr qint64 kTickMs = 10;
constexpr qint64 kSecondMs = 1000;
// 名稱裡不會有的控制字元，拿來分開欄位、參數與紀錄 / Control characters that names do not contain separate the fields, arguments and records.
constexpr char kField = '\x1f';
constexpr char kArgument = '\x1d';
constexpr char kRecord = '\x1e';
constexpr std::array kToolDistributions{"docker-desktop", "rancher-desktop", "podman-"};

// 迴圈裡只用 sh 內建的指令，像是代理的程序才啟動別的程式；發行版裡常常有上百個程序
// The loop uses nothing but what sh has built in, and starts programs only for processes that may be agents. A distribution often has a hundred
// processes.
constexpr char kScript[] = R"sh(export LC_ALL=C
sessions=$HOME/.claude/sessions
row() { printf '%s\037' "$@"; printf '\036'; }
fields() { line=; read -r line < "/proc/$1/stat"; set -- ${line##*) }; parent=${2:-0}; started=${20:-0}; }
{
row clock "$(date +%s)" "$(cat /proc/uptime)"
for folder in /proc/[0-9]*; do
  pid=${folder#/proc/}
  name=
  read -r name < "$folder/comm"
  session=$sessions/$pid.json
  [ -f "$session" ] || case $name in @NAMES@) ;; *) continue ;; esac
  fields "$pid"
  since=$started
  above=
  steps=0
  while [ "$parent" -gt 1 ] && [ "$steps" -lt 32 ]; do
    above="$above $parent"
    steps=$((steps + 1))
    fields "$parent"
  done
  row process "$pid" "$name" "$since" "$above" "$(readlink "$folder/cwd")" \
    "$(tr '\000' '\n' < "$folder/environ" | sed -n 's/^@TERMINAL@=//p' | head -n 1)" \
    "$(tr '\000\n' '\035 ' < "$folder/cmdline" | head -c 4096)" \
    "$([ -f "$session" ] && head -c 65536 "$session")"
done
} 2>/dev/null
)sh";

struct Process {
    qint64 pid = 0;
    QString name;
    qint64 started = 0;
    QList<qint64> above;
    QString folder;
    QString terminal;
    QStringList arguments;
    QJsonObject session;
};

std::optional<Process> readProcess(const QList<QByteArray>& fields, qint64 bootMs) {
    constexpr qsizetype kFields = 9;
    if (fields.size() < kFields || fields.at(0) != "process") {
        return std::nullopt;
    }
    Process process{fields.at(1).toLongLong(), QString::fromUtf8(fields.at(2)), bootMs + fields.at(3).toLongLong() * kTickMs, {}, QString::fromUtf8(fields.at(5)),
                    QString::fromUtf8(fields.at(6)).trimmed(), {}, QJsonDocument::fromJson(fields.at(8)).object()};
    for (const QByteArray& each : fields.at(4).split(' ')) {
        if (!each.isEmpty()) {
            process.above.append(each.toLongLong());
        }
    }
    for (const QByteArray& each : fields.at(7).split(kArgument)) {
        process.arguments.append(QString::fromUtf8(each));
    }
    while (!process.arguments.isEmpty() && process.arguments.constLast().isEmpty()) {
        process.arguments.removeLast();
    }
    return process;
}

/// 開機的時間；看不懂時是 0 / When it booted, or 0 when that cannot be read.
qint64 bootTime(const QList<QByteArray>& fields) {
    constexpr qsizetype kFields = 3;
    const double uptime = fields.size() >= kFields ? fields.at(2).split(' ').constFirst().toDouble() : 0;
    return uptime > 0 && fields.at(0) == "clock" ? fields.at(1).toLongLong() * kSecondMs - static_cast<qint64>(uptime * kSecondMs) : 0;
}

/// 執行 wsl.exe；沒有在時限內好好結束時沒有 / Runs wsl.exe. Nothing when it did not end well in time.
std::optional<QByteArray> ask(const QString& program, const QStringList& arguments, const QByteArray& input, bool* silent) {
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("WSL_UTF8"), QStringLiteral("1"));
    process.setProcessEnvironment(environment);
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(program, arguments);
    process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(kAnswerMs)) {
        *silent = process.error() == QProcess::Timedout;
        process.kill();
        process.waitForFinished();
        return std::nullopt;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 ? std::optional(process.read(kMaxOutput)) : std::nullopt;
}

/// WSL 有沒有在執行，從已經列好的程序就看得出來 / Whether WSL runs, which the processes listed already tell.
bool runsWsl(const QList<ProcessInfo>& processes) {
    return std::any_of(processes.cbegin(), processes.cend(), [](const ProcessInfo& process) {
        return process.name.startsWith(QLatin1StringView("vmmem"), Qt::CaseInsensitive) || process.name.compare(QLatin1StringView("wsl.exe"), Qt::CaseInsensitive) == 0;
    });
}

}  // namespace

QString WslAgents::defaultProgram() {
#ifdef Q_OS_WIN
    // 完整路徑，才不會執行到專案裡同名的檔案 / The full path, so that a file of that name in a project is never run.
    return qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows")) + QStringLiteral("\\System32\\wsl.exe");
#else
    return {};
#endif
}

QList<RunningAgent> WslAgents::find(const QList<ProcessInfo>& processes) {
    if (program_.isEmpty() || !runsWsl(processes)) {
        agents_.clear();
        asked_.invalidate();
        return {};
    }
    if (asked_.isValid() && !asked_.hasExpired(waitMs_)) {
        return agents_;
    }
    agents_.clear();
    bool silent = false;
    const QStringList distributions = runningDistributions(ask(program_, {QStringLiteral("--list"), QStringLiteral("--running"), QStringLiteral("--quiet")}, {}, &silent).value_or(QByteArray()));
    for (const QString& distribution : distributions) {
        if (!silent) {
            agents_.append(readWslAgents(ask(program_, {QStringLiteral("--distribution"), distribution, QStringLiteral("--exec"), QStringLiteral("/bin/sh")}, wslAgentScript(), &silent).value_or(QByteArray()), distribution));
        }
    }
    // 只在列出程序時才會問，少算一點才不會剛好錯過而多等一輪 / It is asked only when the processes are listed, so a little less keeps it from just missing one and
    // waiting for the next.
    waitMs_ = silent ? kPauseMs : (agents_.isEmpty() ? kIdleMs : kBusyMs) - kSlackMs;
    asked_.start();
    return agents_;
}

QStringList runningDistributions(const QByteArray& output) {
    // 舊版的 wsl.exe 不管 WSL_UTF8，寫出 UTF-16 / Older versions of wsl.exe ignore WSL_UTF8 and write UTF-16.
    const QString text = output.contains('\0') ? QString::fromUtf16(reinterpret_cast<const char16_t*>(output.constData()), output.size() / 2) : QString::fromUtf8(output);
    // 名稱只能有這些字元；「沒有執行中的發行版」這種訊息就不會被當成名稱 / Names consist of these characters only, so a message such as "There are no running
    // distributions" is never taken for one.
    static const QRegularExpression name(QStringLiteral("\\A[A-Za-z0-9._][A-Za-z0-9._-]*\\z"));
    static const QRegularExpression lineEnd(QStringLiteral("[\\r\\n\\x{feff}]+"));
    QStringList names = text.split(lineEnd, Qt::SkipEmptyParts);
    names.removeIf([](const QString& each) {
        return !name.match(each).hasMatch()
               || std::any_of(kToolDistributions.cbegin(), kToolDistributions.cend(), [&each](const char* tool) { return each.startsWith(QLatin1StringView(tool), Qt::CaseInsensitive); });
    });
    return names;
}

QByteArray wslAgentScript() {
    QStringList names = agentProgramNames();
    // 有的在名稱後面加上版本，例如 python3.12 / Some have their version behind the name, such as python3.12.
    for (QString& name : names) {
        name.append(u'*');
    }
    // Linux 的 node 把主執行緒改名為 MainThread / Node on Linux names its main thread MainThread.
    names.append(QStringLiteral("MainThread"));
    return QByteArray(kScript).replace("@NAMES@", names.join(u'|').toUtf8()).replace("@TERMINAL@", kAgentTerminalVariable);
}

QList<RunningAgent> readWslAgents(const QByteArray& output, const QString& distribution) {
    QList<RunningAgent> agents;
    qint64 bootMs = 0;
    for (const QByteArray& record : output.split(kRecord)) {
        const QList<QByteArray> fields = record.split(kField);
        bootMs = bootMs == 0 ? bootTime(fields) : bootMs;
        const std::optional<Process> process = readProcess(fields, bootMs);
        if (!process) {
            continue;
        }
        std::optional<RunningAgent> agent = registeredClaude(process->session, process->pid, QDateTime::fromMSecsSinceEpoch(process->started, QTimeZone::UTC));
        const QString name = agent ? QString() : agentOfProcess(process->name, process->arguments);
        if (!agent && name.isEmpty()) {
            continue;
        }
        if (!agent) {
            agent = RunningAgent{.pid = process->pid, .agent = name, .folder = process->folder, .since = QDateTime::fromMSecsSinceEpoch(process->started, QTimeZone::UTC)};
        }
        agent->folder = pathFromWsl(agent->folder, distribution);
        agent->lineage = QList<qint64>{process->pid} + process->above;
        agent->distribution = distribution;
        agent->terminal = process->terminal;
        agents.append(*agent);
    }
    keepUpperAgents(agents);
    return agents;
}

QString pathFromWsl(const QString& path, const QString& distribution) {
    static const QRegularExpression drive(QStringLiteral("\\A/mnt/([a-z])(/.*)?\\z"));
    const QRegularExpressionMatch match = drive.match(path);
    if (match.hasMatch()) {
        const QString rest = match.captured(2);
        return match.captured(1).toUpper() + u':' + (rest.isEmpty() ? QStringLiteral("/") : rest);
    }
    return path.startsWith(u'/') ? QStringLiteral("//wsl.localhost/") + distribution + path : QString();
}

}  // namespace je
