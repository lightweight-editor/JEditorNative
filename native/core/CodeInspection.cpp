#include "core/CodeInspection.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/InspectionRules.h"
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/Notebook.h"
#include "core/Settings.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>

static QByteArray inspectionScript(const QString& name) {
    Q_INIT_RESOURCE(inspections);
    QFile file(QStringLiteral(":/inspections/") + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

namespace je {

namespace {

QJsonDocument parseFromFirst(const QByteArray& json, char opening) {
    // 前面可能有警告文字 / Warnings may come before the JSON.
    const qsizetype start = json.indexOf(opening);
    return start >= 0 ? QJsonDocument::fromJson(json.mid(start)) : QJsonDocument();
}

DiagnosticSeverity pyrightSeverity(const QString& name) {
    if (name == QStringLiteral("error")) {
        return DiagnosticSeverity::Error;
    }
    return name == QStringLiteral("warning") ? DiagnosticSeverity::Warning : DiagnosticSeverity::Information;
}

// ruff 的行與欄從 1 起算 / ruff's rows and columns are 1-based.
LspPosition ruffPosition(const QJsonObject& location) {
    return {std::max(0, location.value("row").toInt() - 1), std::max(0, location.value("column").toInt() - 1)};
}

ProblemsByFile ruffDiagnostics(const QJsonArray& issues, const QString& rule) {
    ProblemsByFile problems;
    for (const QJsonValue& value : issues) {
        const QJsonObject item = value.toObject();
        const QString code = item.value("code").toString();
        if (!rule.isEmpty() && code != rule) {
            continue;
        }
        Diagnostic diagnostic;
        diagnostic.range = {ruffPosition(item.value("location").toObject()), ruffPosition(item.value("end_location").toObject())};
        // 語法錯誤沒有規則代碼，算錯誤；其他規則是警告，和 PyCharm 的檢查等級相近
        // Syntax errors have no rule code and count as errors; rules are warnings, close to PyCharm's levels.
        diagnostic.severity = code.isEmpty() ? DiagnosticSeverity::Error : DiagnosticSeverity::Warning;
        diagnostic.message = item.value("message").toString();
        diagnostic.source = QStringLiteral("Ruff");
        diagnostic.code = code;
        diagnostic.notebookCell = item.value("cell").toInt() - 1;
        problems[QDir::cleanPath(QDir::fromNativeSeparators(item.value("filename").toString()))].append(diagnostic);
    }
    return problems;
}

ProblemsByFile pyrightDiagnostics(const QJsonArray& issues, const QString& rule) {
    ProblemsByFile problems;
    for (const QJsonValue& value : issues) {
        const QJsonObject item = value.toObject();
        if (!rule.isEmpty() && item.value("rule").toString() != rule) {
            continue;
        }
        Diagnostic diagnostic;
        diagnostic.range = parseRange(item.value("range"));
        diagnostic.severity = pyrightSeverity(item.value("severity").toString());
        diagnostic.message = item.value("message").toString();
        diagnostic.source = QStringLiteral("basedpyright");
        diagnostic.code = item.value("rule").toString();
        problems[QDir::cleanPath(QDir::fromNativeSeparators(item.value("file").toString()))].append(diagnostic);
    }
    return problems;
}

}  // namespace

ProblemsByFile parseRuffJson(const QByteArray& json) {
    return ruffDiagnostics(parseFromFirst(json, '[').array(), {});
}

ProblemsByFile parsePyrightJson(const QByteArray& json) {
    const auto report = parseFromFirst(json, '{').object();
    return pyrightDiagnostics(report.value("generalDiagnostics").toArray(), {});
}

void mergeProblems(ProblemsByFile& into, const ProblemsByFile& from) {
    QHash<QString, QString> known;
    for (auto it = into.cbegin(); it != into.cend(); ++it) {
        known.insert(pathKey(it.key()), it.key());
    }
    for (auto it = from.cbegin(); it != from.cend(); ++it) {
        const QString key = pathKey(it.key());
        if (!known.contains(key)) {
            known.insert(key, it.key());
        }
        into[known.value(key)].append(it.value());
    }
}

ProblemsByFile withoutExcluded(const ProblemsByFile& problems, const QString& root, const QStringList& excluded) {
    if (excluded.isEmpty()) {
        return problems;
    }
    QStringList prefixes;
    for (const QString& folder : excluded) {
        prefixes.append(pathKey(QDir(root).filePath(folder)) + u'/');
    }
    ProblemsByFile kept;
    for (auto it = problems.cbegin(); it != problems.cend(); ++it) {
        const QString key = pathKey(it.key());
        const bool skip = std::any_of(prefixes.cbegin(), prefixes.cend(), [&key](const QString& prefix) { return key.startsWith(prefix); });
        if (!skip) {
            kept.insert(it.key(), it.value());
        }
    }
    return kept;
}

namespace {

constexpr qint64 kMaxReportBytes = 12 * 1024 * 1024;
constexpr int kMaxResults = 3000;
constexpr qint64 kColumnReadLimit = 8 * 1024 * 1024;
constexpr int kCancellationMs = 75;
constexpr int kFileTimeoutMs = 30000;
constexpr int kProjectTimeoutMs = 180000;

struct InspectionReport {
    ProblemsByFile problems;
    QStringList errors;
};

using Tool = InspectionTool;

bool enabled(const InspectionRequest& request, Tool tool) {
    if (request.build) {
        return tool == Tool::Builtin;
    }
    if (request.rule.isEmpty()) {
        return tool == Tool::Builtin || !request.document;
    }
    const auto* rule = findInspectionRule(request.rule);
    return rule && rule->tool == tool;
}

struct Job {
    Tool tool;
    QString program;
    QStringList arguments;
    QByteArray input;
    QByteArray output;
    QString error;
};

QByteArray pythonInput(const InspectionRequest& request, const std::atomic_bool* cancel) {
    QJsonArray rules;
    QSet<InspectionTarget> targets;
    for (const auto& rule : inspectionRules()) {
        if (request.rule.isEmpty() ? rule.enabledByDefault : rule.code == request.rule) {
            rules.append(rule.code);
            targets.insert(rule.target);
            if (rule.supports(InspectionTarget::Python)) {
                targets.insert(InspectionTarget::Python);
            }
        }
    }
    QJsonArray files;
    QJsonObject documents;
    QJsonObject profiles;
    const auto explicitRules = inspectionProfiles(request.root);
    const auto append = [&](const QString& path) {
        const auto target = inspectionTarget(path);
        if (target == InspectionTarget::Unsupported) {
            return;
        }
        const auto selected = explicitRules.constFind(pathKey(path));
        if (request.rule.isEmpty() && selected != explicitRules.cend()) {
            if (selected->isEmpty()) {
                return;
            }
            profiles.insert(path, QJsonArray::fromStringList(selected.value()));
        } else if (!targets.contains(target)) {
            return;
        }
        files.append(path);
    };
    if (request.document) {
        append(request.document->path);
        documents.insert(request.document->path, request.document->text);
    } else {
        const auto paths = request.files.isEmpty()
                           ? scanProjectFiles(request.root, FileIndex::kFileLimit, cancel, request.excluded)
                           : request.files;
        const QDir root(request.root);
        for (const auto& relative : paths) {
            if (cancel->load()) {
                return {};
            }
            append(root.filePath(relative));
        }
    }
    const QJsonObject input{{"files", files}, {"rules", rules}, {"profiles", profiles},
                            {"documents", documents}, {"limit", kMaxResults}};
    return QJsonDocument(input).toJson(QJsonDocument::Compact);
}

QByteArray buildInput(const ProjectLayout& layout, const std::atomic_bool* cancel) {
    // 先存檔再掃描，建置也能找到尚未進入導覽索引的新檔案。
    // Rescan after Save All to include new sources absent from the last navigation index.
    const auto paths = scanProjectFiles(layout, FileIndex::kFileLimit, cancel);
    const QDir root(layout.root());
    QJsonArray files;
    for (const auto& relative : paths) {
        if (cancel->load()) {
            return {};
        }
        if (relative.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive)
            || relative.endsWith(QStringLiteral(".pyw"), Qt::CaseInsensitive)) {
            files.append(QDir::cleanPath(root.filePath(relative)));
        }
    }
    const auto cache = QDir(configDirectory()).absoluteFilePath(QStringLiteral("cache/python-build"));
    return QJsonDocument(QJsonObject{{"files", files}, {"cache", cache}, {"limit", kMaxResults},
                                     {"limited", paths.size() >= FileIndex::kFileLimit}}).toJson(QJsonDocument::Compact);
}

QList<Job> plan(const InspectionRequest& request, const std::atomic_bool* cancel) {
    QList<Job> jobs;
    if (enabled(request, Tool::Builtin) && !request.python.isEmpty()) {
        const auto script = inspectionScript(request.build ? QStringLiteral("PythonBuild.py") : QStringLiteral("PythonInspections.py"));
        // Windows 命令列長度受限。只編譯資源中的固定位元組，其後的專案資料只按 JSON 讀取。
        // Avoid the Windows command-line limit. Compile exactly the resource bytes, followed by JSON data.
        const auto loader = QStringLiteral("import sys;exec(compile(sys.stdin.buffer.read(%1),'<inspections>','exec'))")
                                .arg(script.size());
        jobs.append({Tool::Builtin, request.python, {"-I", "-B", "-S", "-c", loader},
                     script + (request.build ? buildInput(*request.build, cancel) : pythonInput(request, cancel)), {}, {}});
    }
    if (enabled(request, Tool::Ruff) && !request.ruff.isEmpty()) {
        // 即使專案設定了 fix 也不能在檢查時寫入檔案。
        // Inspection is read-only even in projects with fix enabled in ruff.toml.
        QStringList arguments = {"check", "--no-fix", "--no-fix-only", "--output-format", "json", "--exit-zero"};
        if (const auto* rule = findInspectionRule(request.rule)) {
            arguments << QStringLiteral("--select") << rule->code;
            if (rule->preview) {
                arguments << QStringLiteral("--preview");
            }
        }
        QByteArray input;
        if (request.document) {
            arguments << QStringLiteral("--stdin-filename") << request.document->path << QStringLiteral("-");
            input = request.document->text.toUtf8();
        } else {
            for (const QString& folder : request.excluded) {
                arguments << QStringLiteral("--extend-exclude") << folder;
            }
            arguments << QStringLiteral(".");
        }
        jobs.append({Tool::Ruff, request.ruff, arguments, input, {}, {}});
    }
    if (enabled(request, Tool::Pyright) && !request.pyright.isEmpty()) {
        const auto path = request.document ? request.document->path : request.root;
        jobs.append({Tool::Pyright, request.pyright, {"--outputjson", path}, {}, {}, {}});
    }
    return jobs;
}

void collect(Job& job, QProcess* process) {
    if (!job.error.isEmpty()) {
        process->readAllStandardOutput();
        return;
    }
    job.output.append(process->readAllStandardOutput());
    if (job.output.size() > kMaxReportBytes) {
        job.error = QObject::tr("Inspection output exceeded the limit for %1").arg(QFileInfo(job.program).fileName());
        job.output.clear();
        process->kill();
    }
}

void execute(QList<Job>& jobs, const InspectionRequest& request, const std::atomic_bool* cancel) {
    // 使用工作執行緒自己的事件迴圈，可同時讀取每支工具的輸出。
    // A worker-local event loop drains the tools concurrently, including their final bytes.
    QEventLoop loop;
    QElapsedTimer elapsed;
    elapsed.start();
    QList<QProcess*> children;
    for (Job& job : jobs) {
        if (cancel->load()) {
            break;
        }
        auto* process = new QProcess(&loop);
        children.append(process);
        process->setWorkingDirectory(request.root);
        process->setStandardErrorFile(QProcess::nullDevice());
        QObject::connect(process, &QProcess::readyReadStandardOutput, &loop, [&job, process] { collect(job, process); });
        QObject::connect(process, &QProcess::started, &loop, [&job, process] {
            if (!job.input.isEmpty()) {
                process->write(job.input);
                job.input.clear();
            }
            process->closeWriteChannel();
        });
        process->start(job.program, job.arguments);
    }
    const int timeout = request.document ? kFileTimeoutMs : kProjectTimeoutMs;
    QTimer pulse;
    QObject::connect(&pulse, &QTimer::timeout, &loop, [&] {
        bool active = false;
        for (int i = 0; i < children.size(); ++i) {
            auto* process = children.at(i);
            if (process->state() == QProcess::NotRunning) {
                continue;
            }
            active = true;
            if (cancel->load() || elapsed.elapsed() >= timeout) {
                jobs[i].error = QObject::tr("Inspection timed out for %1").arg(QFileInfo(jobs.at(i).program).fileName());
                process->kill();
            }
        }
        if (!active) {
            loop.quit();
        }
    });
    pulse.start(kCancellationMs);
    loop.exec();
    for (int i = 0; i < children.size(); ++i) {
        auto* process = children.at(i);
        auto& job = jobs[i];
        collect(job, process);
        if (job.error.isEmpty() && process->error() == QProcess::FailedToStart) {
            job.error = QObject::tr("Could not start %1: %2").arg(QFileInfo(job.program).fileName(), process->errorString());
        } else if (job.error.isEmpty() && (process->exitStatus() != QProcess::NormalExit
                   || (process->exitCode() != 0 && !(job.tool == Tool::Pyright && process->exitCode() == 1)))) {
            job.error = QObject::tr("Inspection failed for %1").arg(QFileInfo(job.program).fileName());
        }
    }
}

ProblemsByFile parseBuiltin(const QByteArray& output, QStringList& errors) {
    const auto report = QJsonDocument::fromJson(output).object();
    if (!report.value("diagnostics").isArray()) {
        errors.append(QObject::tr("The Python inspection report is invalid."));
        return {};
    }
    if (report.contains("built")) {
        errors.append(QObject::tr("Python build finished. %1 compiled, %2 unchanged, %3 failed.")
                          .arg(report.value("built").toInt()).arg(report.value("unchanged").toInt()).arg(report.value("failed").toInt()));
        if (report.value("limited").toBool()) {
            errors.append(QObject::tr("The project file limit was reached. Some files may have been skipped."));
        }
    }
    if (const int skipped = report.value("skipped").toInt()) {
        errors.append(QObject::tr("Skipped %1 unreadable, oversized or unsupported files or cells.").arg(skipped));
    }
    if (report.value("truncated").toBool()) {
        errors.append(QObject::tr("Inspection results were truncated."));
    }
    QHash<QString, QString> titles;
    for (const auto& rule : inspectionRules()) {
        titles.insert(rule.code, rule.title);
    }
    ProblemsByFile problems;
    for (const auto& value : report.value("diagnostics").toArray()) {
        const auto item = value.toObject();
        Diagnostic diagnostic;
        diagnostic.source = QStringLiteral("JEditor");
        diagnostic.code = item.value("rule").toString();
        const bool build = diagnostic.code == QStringLiteral("PYCOMPILE");
        diagnostic.message = build ? QObject::tr("Python compilation failed") : titles.value(diagnostic.code);
        if (const auto detail = item.value("detail").toString(); !detail.isEmpty()) {
            diagnostic.message += QStringLiteral("  (%1)").arg(detail);
        }
        const int line = item.value("line").toInt();
        diagnostic.range = {{line, item.value("character").toInt()}, {line, item.value("end").toInt()}};
        diagnostic.notebookCell = item.value("cell").toInt(-1);
        diagnostic.severity = build || diagnostic.code == "JE005" || diagnostic.code == "JE008"
                              ? DiagnosticSeverity::Error : DiagnosticSeverity::Warning;
        problems[QDir::cleanPath(item.value("path").toString())].append(diagnostic);
    }
    return problems;
}

void limitResults(InspectionReport& report) {
    int remaining = kMaxResults;
    QStringList paths = report.problems.keys();
    paths.sort(Qt::CaseInsensitive);
    bool truncated = false;
    for (const QString& path : std::as_const(paths)) {
        auto& diagnostics = report.problems[path];
        if (diagnostics.size() > remaining) {
            truncated = true;
            diagnostics.resize(remaining);
        }
        remaining -= static_cast<int>(diagnostics.size());
        if (diagnostics.isEmpty()) {
            report.problems.remove(path);
        }
    }
    if (truncated) {
        report.errors.append(QObject::tr("Inspection results were truncated."));
    }
}

void mapRuffColumns(const QString& source, QList<LspPosition*> positions) {
    // Ruff 的欄位按 Unicode 字元計數。依位置排序後只讀一次文字，避免每個問題都從頭算起。
    // Ruff counts Unicode scalars. Walk the sorted positions together so the source is read only once.
    std::sort(positions.begin(), positions.end(), [](const auto* a, const auto* b) {
        return a->line == b->line ? a->character < b->character : a->line < b->line;
    });
    int row = 0;
    int column = 0;
    qsizetype at = 0;
    qsizetype start = 0;
    for (auto* pos : std::as_const(positions)) {
        while (row < pos->line) {
            const auto next = source.indexOf(u'\n', at);
            if (next == -1) {
                return;
            }
            start = at = next + 1;
            column = 0;
            ++row;
        }
        while (column < pos->character && at < source.size() && source.at(at) != u'\n') {
            ++at;
            if (at < source.size() && source.at(at).isLowSurrogate()) {
                ++at;
            }
            ++column;
        }
        pos->character = static_cast<int>(at - start);
    }
}

void fixRuffLocations(ProblemsByFile& report, const InspectionRequest& request, const std::atomic_bool* cancel) {
    for (auto file = report.begin(); file != report.end() && !cancel->load(); ++file) {
        QHash<int, QList<LspPosition*>> positions;
        for (auto& problem : file.value()) {
            auto& list = positions[problem.notebookCell];
            list.append(&problem.range.start);
            list.append(&problem.range.end);
        }
        if (request.document && pathKey(request.document->path) == pathKey(file.key())) {
            mapRuffColumns(request.document->text, positions.take(-1));
            continue;
        }
        QFile source(file.key());
        if (source.size() > kColumnReadLimit || !source.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray data = source.read(kColumnReadLimit);
        if (positions.contains(-1)) {
            mapRuffColumns(QString::fromUtf8(data), positions.take(-1));
        }
        if (!positions.isEmpty()) {
            const auto cells = QJsonDocument::fromJson(data).object().value("cells").toArray();
            for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
                const auto text = notebookText(cells.at(it.key()).toObject().value("source"));
                mapRuffColumns(text, it.value());
            }
        }
    }
}

void discoverInspectionTools(InspectionRequest& request) {
    const auto dirs = virtualEnvBinDirs(request.root);
    if (enabled(request, Tool::Ruff) && request.ruff.isEmpty()) {
        request.ruff = findProgram(QStringLiteral("ruff"), dirs);
    }
    if (enabled(request, Tool::Pyright) && request.pyright.isEmpty()) {
        request.pyright = findProgram(QStringLiteral("basedpyright"), dirs);
        if (request.pyright.isEmpty()) {
            request.pyright = findProgram(QStringLiteral("pyright"), dirs);
        }
    }
}

InspectionReport inspect(InspectionRequest request, const std::shared_ptr<std::atomic_bool>& cancel) {
    if (request.discoverTools && !cancel->load()) {
        discoverInspectionTools(request);
    }
    auto jobs = plan(request, cancel.get());
    if (cancel->load()) {
        return {};
    }
    if (jobs.isEmpty()) {
        if (const auto* rule = findInspectionRule(request.rule)) {
            const auto tool = rule->tool == Tool::Ruff ? QStringLiteral("Ruff") : QStringLiteral("Pyright");
            return {{}, {QObject::tr("Install %1 in the project environment or add it to PATH.").arg(tool)}};
        }
        return {{}, {QObject::tr("Choose a Python interpreter in Settings or install Ruff or Pyright for project inspection.")}};
    }
    execute(jobs, request, cancel.get());
    InspectionReport report;
    for (const Job& job : std::as_const(jobs)) {
        if (cancel->load()) {
            return {};
        }
        if (!job.error.isEmpty()) {
            report.errors.append(job.error);
            continue;
        }
        switch (job.tool) {
            case Tool::Builtin:
                mergeProblems(report.problems, parseBuiltin(job.output, report.errors));
                break;
            case Tool::Ruff: {
                const auto json = parseFromFirst(job.output, '[');
                if (!json.isArray()) {
                    report.errors.append(QObject::tr("Inspection failed for %1").arg(QStringLiteral("Ruff")));
                    break;
                }
                auto diagnostics = ruffDiagnostics(json.array(), request.rule);
                fixRuffLocations(diagnostics, request, cancel.get());
                mergeProblems(report.problems, diagnostics);
                break;
            }
            case Tool::Pyright: {
                const auto issues = parseFromFirst(job.output, '{').object().value("generalDiagnostics");
                if (!issues.isArray()) {
                    report.errors.append(QObject::tr("Inspection failed for %1").arg(QStringLiteral("Pyright")));
                    break;
                }
                mergeProblems(report.problems, pyrightDiagnostics(issues.toArray(), request.rule));
                break;
            }
        }
    }
    if (!request.document) {
        report.problems = withoutExcluded(report.problems, request.root, request.excluded);
    }
    limitResults(report);
    return report;
}

}  // namespace

InspectionRunner::InspectionRunner(QObject* parent) : QObject(parent) {}

InspectionRunner::~InspectionRunner() {
    if (cancel_) {
        cancel_->store(true);
    }
}

void InspectionRunner::stop() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
        emit runningChanged(false);
    }
}

bool InspectionRunner::startBuild(const ProjectLayout& layout, const QString& python) {
    if (layout.root().isEmpty()) {
        return false;
    }
    InspectionRequest request;
    request.root = layout.root();
    request.build = layout;
    request.python = python;
    return start(request);
}

bool InspectionRunner::start(const InspectionRequest& request) {
    const QPointer<InspectionRunner> guard(this);
    const auto generation = ++generation_;
    stop();
    if (!guard || generation != generation_) {
        return false;
    }
    const bool available = (enabled(request, Tool::Builtin) && !request.python.isEmpty())
                           || (enabled(request, Tool::Ruff) && !request.ruff.isEmpty())
                           || (enabled(request, Tool::Pyright) && !request.pyright.isEmpty());
    if (!available && !(request.discoverTools && (enabled(request, Tool::Ruff) || enabled(request, Tool::Pyright)))) {
        return false;
    }
    build_ = request.build.has_value();
    cancel_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<InspectionReport>(this);
    BackgroundTasks::instance().watch(watcher, build_ ? tr("Build Project") : tr("Inspect Code"), [this, ticket = cancel_] {
        if (ticket == cancel_) {
            stop();
        }
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, ticket = cancel_, generation, guard] {
        watcher->deleteLater();
        if (ticket != cancel_) {
            return;
        }
        cancel_.reset();
        const auto report = watcher->result();
        // 狀態回呼可能在訊號返回前啟動又取消另一個檢查。
        // A status handler can start and cancel a newer run before returning.
        emit runningChanged(false);
        if (guard && generation == generation_) {
            emit finished(report.problems, report.errors);
        }
    });
    watcher->setFuture(QtConcurrent::run(inspect, request, cancel_));
    emit runningChanged(true);
    return true;
}

}  // namespace je
