#include "core/CodeInspection.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include <algorithm>

namespace je {

namespace {

constexpr int kStopWaitMs = 1000;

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

}  // namespace

ProblemsByFile parseRuffJson(const QByteArray& json) {
    ProblemsByFile problems;
    for (const QJsonValue& value : parseFromFirst(json, '[').array()) {
        const QJsonObject item = value.toObject();
        Diagnostic diagnostic;
        diagnostic.range = {ruffPosition(item.value("location").toObject()), ruffPosition(item.value("end_location").toObject())};
        // 語法錯誤沒有規則代碼，算錯誤；其他規則是警告，和 PyCharm 的檢查等級相近
        // Syntax errors have no rule code and count as errors; rules are warnings, close to PyCharm's levels.
        const QString code = item.value("code").toString();
        diagnostic.severity = code.isEmpty() ? DiagnosticSeverity::Error : DiagnosticSeverity::Warning;
        diagnostic.message = item.value("message").toString();
        diagnostic.source = QStringLiteral("Ruff");
        diagnostic.code = code;
        problems[QDir::cleanPath(item.value("filename").toString())].append(diagnostic);
    }
    return problems;
}

ProblemsByFile parsePyrightJson(const QByteArray& json) {
    ProblemsByFile problems;
    const QJsonObject root = parseFromFirst(json, '{').object();
    for (const QJsonValue& value : root.value("generalDiagnostics").toArray()) {
        const QJsonObject item = value.toObject();
        Diagnostic diagnostic;
        diagnostic.range = parseRange(item.value("range"));
        diagnostic.severity = pyrightSeverity(item.value("severity").toString());
        diagnostic.message = item.value("message").toString();
        diagnostic.source = QStringLiteral("basedpyright");
        diagnostic.code = item.value("rule").toString();
        problems[QDir::cleanPath(item.value("file").toString())].append(diagnostic);
    }
    return problems;
}

void mergeProblems(ProblemsByFile& into, const ProblemsByFile& from) {
    for (auto it = from.cbegin(); it != from.cend(); ++it) {
        // 同一個檔案的路徑寫法可能不同（大小寫、斜線）：用 pathKey 找既有的那一筆
        // The same file may be spelled differently (case, slashes): find the existing entry by pathKey.
        QString existing = it.key();
        for (auto known = into.cbegin(); known != into.cend(); ++known) {
            if (pathKey(known.key()) == pathKey(it.key())) {
                existing = known.key();
                break;
            }
        }
        into[existing].append(it.value());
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

InspectionRunner::InspectionRunner(QObject* parent) : QObject(parent) {}

InspectionRunner::~InspectionRunner() {
    stop();
}

void InspectionRunner::stop() {
    for (QProcess* process : std::as_const(processes_)) {
        process->disconnect(this);
        process->kill();
        process->waitForFinished(kStopWaitMs);
        process->deleteLater();
    }
    processes_.clear();
    pending_ = 0;
}

bool InspectionRunner::start(const QString& root, const QStringList& excluded, const QString& ruff, const QString& pyright) {
    stop();
    root_ = root;
    excluded_ = excluded;
    results_.clear();
    errors_.clear();
    if (!ruff.isEmpty()) {
        QStringList arguments = {QStringLiteral("check"), QStringLiteral("--output-format"), QStringLiteral("json"),
                                 QStringLiteral("--exit-zero")};
        for (const QString& folder : excluded) {
            arguments << QStringLiteral("--extend-exclude") << folder;
        }
        arguments << QStringLiteral(".");
        launch(ruff, arguments, true);
    }
    if (!pyright.isEmpty()) {
        launch(pyright, {QStringLiteral("--outputjson"), root}, false);
    }
    return pending_ > 0;
}

void InspectionRunner::launch(const QString& program, const QStringList& arguments, bool isRuff) {
    auto* process = new QProcess(this);
    process->setWorkingDirectory(root_);
    processes_.append(process);
    ++pending_;
    connect(process, &QProcess::finished, this, [this, process, isRuff] {
        const QByteArray output = process->readAllStandardOutput();
        mergeProblems(results_, isRuff ? parseRuffJson(output) : parsePyrightJson(output));
        onProcessDone();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, program](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            errors_.append(tr("Could not start %1: %2").arg(QFileInfo(program).fileName(), process->errorString()));
            onProcessDone();
        }
    });
    process->start(program, arguments);
}

void InspectionRunner::onProcessDone() {
    if (--pending_ > 0) {
        return;
    }
    for (QProcess* process : std::as_const(processes_)) {
        process->deleteLater();
    }
    processes_.clear();
    pending_ = 0;
    emit finished(withoutExcluded(results_, root_, excluded_), errors_);
}

}  // namespace je
