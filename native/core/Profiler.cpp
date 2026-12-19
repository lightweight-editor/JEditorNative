#include "core/Profiler.h"

#include "core/LspTypes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>

#include <cmath>
#include <utility>

static QByteArray profileRunner() {
    static const QByteArray script = [] {
        Q_INIT_RESOURCE(profile);
        QFile source(QStringLiteral(":/profiler/ProfileRunner.py"));
        return source.open(QIODevice::ReadOnly) ? source.readAll() : QByteArray();
    }();
    return script;
}

namespace je {

namespace {

constexpr int kVersion = 2;
constexpr int kMaxNameUnits = 512;
constexpr int kMaxPathUnits = 2048;
constexpr double kMaxSeconds = 365.0 * 24 * 60 * 60;
constexpr auto kRunner = "ProfileRunner.py";

bool duration(double seconds) {
    return std::isfinite(seconds) && seconds >= 0 && seconds <= kMaxSeconds;
}

bool timing(const QJsonArray& row, int calls, int self, bool counted, ProfileTiming& out) {
    out.calls = row.at(calls).toInteger(-1);
    out.selfSeconds = row.at(self).toDouble(-1);
    out.totalSeconds = row.at(self + 1).toDouble(-1);
    // 取樣式分析器沒有次數，必須是 0，介面才不會把取樣數當成呼叫次數。
    // A sampling profiler has no counts. Require zero so the UI never shows samples as calls.
    const bool callsValid = counted ? out.calls > 0 : out.calls == 0;
    return callsValid && duration(out.selfSeconds) && duration(out.totalSeconds);
}

QString sourceFile(QString path, const QDir& working, const QString& runner) {
    // co_filename 可由 compile() 指定。只提供本機 Python 原始檔的跳轉。
    // compile() can forge co_filename. Offer navigation only to local Python source paths.
    if (path.isEmpty() || path.startsWith(u'<') || path.contains(QChar::Null)) {
        return {};
    }
    path = QDir::fromNativeSeparators(path);
    if (path.startsWith(QStringLiteral("//")) || path.startsWith(u':') || path.contains(QStringLiteral("://"))) {
        return {};
    }
    // 以模組執行時 Python 從 getcwd 取得解析過連結的路徑；macOS 上改回 /var 寫法，才與專案的檔案一致
    // Run as a module, Python takes paths from getcwd with links resolved; on macOS fold them back to /var so they
    // match the project's files.
    path = withoutSystemAlias(QDir::cleanPath(working.absoluteFilePath(path)));
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (path == runner || (suffix != "py" && suffix != "pyw" && suffix != "pyi")) {
        return {};
    }
    return path;
}

bool inProject(const QString& path, const QString& root) {
#ifdef Q_OS_WIN
    constexpr auto policy = Qt::CaseInsensitive;
#else
    constexpr auto policy = Qt::CaseSensitive;
#endif
    return !root.isEmpty() && path.startsWith(withoutSystemAlias(root), policy);
}

bool indexFunctions(const QJsonArray& rows, ProfileReport& report, const QDir& working, const QString& root,
                    const QString& runner, const std::atomic_bool& cancel) {
    constexpr int kFields = 7;
    report.functions.reserve(rows.size());
    for (const auto& item : rows) {
        const auto row = item.toArray();
        if (cancel || row.size() != kFields || !row[0].isString() || !row[1].isString()) {
            return false;
        }
        ProfileFunction node;
        node.name = row[0].toString();
        node.line = row[2].toInt(-1);
        node.recursiveCalls = row[4].toInteger(-1);
        if (node.name.size() > kMaxNameUnits || row[1].toString().size() > kMaxPathUnits || node.line < 0
            || !timing(row, 3, 5, report.counted, node.timing) || node.recursiveCalls < 0 || node.recursiveCalls > node.timing.calls) {
            return false;
        }
        if (node.line > 0) {
            node.path = sourceFile(row[1].toString(), working, runner);
            node.inProject = inProject(node.path, root);
        }
        report.functions.append(std::move(node));
    }
    return true;
}

bool indexEdges(const QJsonArray& rows, ProfileReport& report, const std::atomic_bool& cancel) {
    constexpr int kFields = 5;
    report.edges.reserve(rows.size());
    for (const auto& item : rows) {
        const auto row = item.toArray();
        if (cancel || row.size() != kFields) {
            return false;
        }
        ProfileEdge edge;
        edge.caller = row[0].toInt(-1);
        edge.callee = row[1].toInt(-1);
        const auto count = report.functions.size();
        if (edge.caller < 0 || edge.caller >= count || edge.callee < 0 || edge.callee >= count
            || !timing(row, 2, 3, report.counted, edge.timing)) {
            return false;
        }
        const int index = static_cast<int>(report.edges.size());
        report.functions[edge.caller].outgoing.append(index);
        report.functions[edge.callee].incoming.append(index);
        report.edges.append(edge);
    }
    return true;
}

bool validTarget(const RunConfig& config, const RunCommand& command, const QStringList& options) {
    const auto& args = command.arguments;
    const auto start = options.size();
    if (config.kind == RunConfig::Kind::Shell || !command.nativeArguments.isEmpty() || args.size() <= start
        || args.first(start) != options || options.contains("-m") || options.contains("-c")) {
        return false;
    }
    if (args[start] == "-m") {
        return args.size() > start + 1 && !args[start + 1].isEmpty();
    }
    return QDir::isAbsolutePath(args[start]);
}

bool readHeader(const QJsonObject& object, ProfileReport& report) {
    const auto profiler = object.value("profiler").toString();
    report.profiler = profilerFromId(profiler);
    report.counted = object.value("counted").toBool(true);
    report.calls = object.value("calls").toInteger(-1);
    report.elapsedSeconds = object.value("elapsed").toDouble(-1);
    // 取樣太短時可能沒有任何樣本，此時允許空的函式表。
    // A very short sampled run may record no sample, so it may have no functions.
    const bool hasFunctions = report.counted ? report.calls > 0 && !object.value("functions").toArray().isEmpty()
                                             : report.calls >= 0;
    return object.value("version").toInt() == kVersion && profilerId(report.profiler) == profiler
        && object.value("counted").isBool() && report.counted == profilerCountsCalls(report.profiler)
        && duration(report.elapsedSeconds) && hasFunctions && object.value("truncated").isBool()
        && object.value("functions").isArray() && object.value("edges").isArray();
}

}  // namespace

QString profilerId(ProfilerKind kind) {
    switch (kind) {
    case ProfilerKind::CProfile: break;
    case ProfilerKind::YappiWall: return QStringLiteral("yappi-wall");
    case ProfilerKind::YappiCpu: return QStringLiteral("yappi-cpu");
    case ProfilerKind::Pyinstrument: return QStringLiteral("pyinstrument");
    }
    return QStringLiteral("cprofile");
}

ProfilerKind profilerFromId(const QString& id) {
    for (const auto kind : kProfilerKinds) {
        if (profilerId(kind) == id) {
            return kind;
        }
    }
    return ProfilerKind::CProfile;
}

QString profilerPackage(ProfilerKind kind) {
    switch (kind) {
    case ProfilerKind::CProfile: break;
    case ProfilerKind::YappiWall:
    case ProfilerKind::YappiCpu: return QStringLiteral("yappi");
    case ProfilerKind::Pyinstrument: return QStringLiteral("pyinstrument");
    }
    return {};
}

QString profilerLabel(ProfilerKind kind) {
    switch (kind) {
    case ProfilerKind::CProfile: break;
    case ProfilerKind::YappiWall: return QCoreApplication::translate("Profiler", "yappi (wall clock)");
    case ProfilerKind::YappiCpu: return QCoreApplication::translate("Profiler", "yappi (CPU time)");
    case ProfilerKind::Pyinstrument: return QCoreApplication::translate("Profiler", "pyinstrument (sampling)");
    }
    return QCoreApplication::translate("Profiler", "cProfile (built in)");
}

bool profilerCountsCalls(ProfilerKind kind) {
    return kind != ProfilerKind::Pyinstrument;
}

ProfileLaunch prepareProfile(const RunConfig& config, RunCommand command, const QString& directory, ProfilerKind profiler) {
    const auto options = QProcess::splitCommand(config.interpreterOptions);
    if (!validTarget(config, command, options)) {
        return {{}, {}, QCoreApplication::translate("Profiler", "Choose a Python script or module to profile.")};
    }
    const auto source = profileRunner();
    const QString runner = QDir(directory).filePath(QLatin1StringView(kRunner));
    QSaveFile target(runner);
    if (directory.isEmpty() || source.isEmpty() || !target.open(QIODevice::WriteOnly)
        || target.write(source) != source.size() || !target.commit()) {
        return {{}, {}, QCoreApplication::translate("Profiler", "Cannot prepare the profiling script.")};
    }
    // 保留 -X 等直譯器選項，模組的 -m 和引數交給分析工具。
    // Keep interpreter switches such as -X. Forward -m and user arguments to the runner.
    const QString report = QDir(directory).filePath(QStringLiteral("profile.json"));
    command.arguments.insert(options.size(), runner);
    command.arguments.insert(options.size() + 1, report);
    command.arguments.insert(options.size() + 2, profilerId(profiler));
    return {std::move(command), report, {}};
}

ProfileReport readProfileReport(const QString& file, const QString& workingDirectory, const QString& projectRoot,
                                const std::atomic_bool& cancel) {
    using State = ProfileReport::State;
    if (cancel) {
        return {State::Cancelled};
    }
    const QFileInfo info(file);
    QFile input(file);
    if (!info.isFile() || info.isSymLink() || !input.open(QIODevice::ReadOnly)) {
        return {State::Missing};
    }
    const auto bytes = input.read(kMaxProfileBytes + 1);
    if (bytes.size() > kMaxProfileBytes) {
        return {State::TooLarge};
    }
    ProfileReport report;
    const auto object = QJsonDocument::fromJson(bytes).object();
    const auto functions = object.value("functions").toArray();
    const auto edges = object.value("edges").toArray();
    if (!readHeader(object, report)) {
        return {State::Invalid};
    }
    if (functions.size() > kMaxProfileFunctions || edges.size() > kMaxProfileEdges) {
        return {State::TooLarge};
    }
    const QString runner = info.dir().filePath(QLatin1StringView(kRunner));
    const auto root = projectRoot.isEmpty() ? QString() : QDir(projectRoot).absoluteFilePath(QStringLiteral(""));
    const QString prefix = root.isEmpty() || root.endsWith(u'/') ? root : root + u'/';
    if (!indexFunctions(functions, report, QDir(workingDirectory), prefix, runner, cancel)
        || !indexEdges(edges, report, cancel)) {
        return {cancel ? State::Cancelled : State::Invalid};
    }
    report.truncated = object.value("truncated").toBool();
    report.state = State::Ready;
    return report;
}

}  // namespace je
