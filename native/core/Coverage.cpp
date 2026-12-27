#include "core/Coverage.h"

#include "core/LspTypes.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>

#include <algorithm>

namespace je {

namespace {

constexpr qint64 kMaxReportSize = 8 * 1024 * 1024;
constexpr int kMaxRows = 50000;
constexpr int kMaxDepth = 64;
constexpr int kMaxLine = 1024 * 1024;
constexpr int kMaxMarks = 4 * 1024 * 1024;

QSet<int> lineSet(const QJsonValue& value) {
    QSet<int> lines;
    for (const QJsonValue& line : value.toArray()) {
        if (const int number = line.toInt(); number > 0) {
            lines.insert(number);
        }
    }
    return lines;
}

FileCoverage parseFile(const QString& path, const QJsonObject& object) {
    FileCoverage file;
    file.path = path;
    file.executed = lineSet(object.value("executed_lines"));
    file.missing = lineSet(object.value("missing_lines"));
    // missing_branches 是 [來源行, 目的行]；來源行就是「部分覆蓋」的行
    // missing_branches are [from, to] pairs; the from line is the partially covered one.
    for (const QJsonValue& branch : object.value("missing_branches").toArray()) {
        const auto pair = branch.toArray();
        const int from = pair.isEmpty() ? 0 : pair.first().toInt();
        if (from > 0) {
            file.partial.insert(from);
        }
    }
    const QJsonObject summary = object.value("summary").toObject();
    file.statements = summary.value("num_statements").toInt();
    file.coveredStatements = summary.value("covered_lines").toInt();
    file.branches = summary.value("num_branches").toInt();
    file.coveredBranches = summary.value("covered_branches").toInt();
    return file;
}

}  // namespace

CoverageReport parseCoverageJson(const QByteArray& json, const QString& root,
                                 const std::function<QString(const QString&)>& toLocal) {
    CoverageReport report;
    const QJsonObject files = QJsonDocument::fromJson(json).object().value("files").toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        const QString key = toLocal ? toLocal(it.key()) : it.key();
        const QString path = QDir::isAbsolutePath(key) ? key : QDir(root).filePath(key);
        FileCoverage file = parseFile(QDir::cleanPath(QDir::fromNativeSeparators(path)), it.value().toObject());
        report.statements += file.statements;
        report.coveredStatements += file.coveredStatements;
        report.branches += file.branches;
        report.coveredBranches += file.coveredBranches;
        report.files.insert(file.path, std::move(file));
    }
    return report;
}

QList<CoverageMark> coverageMarks(const FileCoverage& file, int lineCount) {
    QList<CoverageMark> marks(std::clamp(lineCount, 0, kMaxLine), CoverageMark::None);
    const auto apply = [&marks](const QSet<int>& lines, CoverageMark mark) {
        for (const int line : lines) {
            if (line > 0 && line <= marks.size()) {
                marks[line - 1] = mark;
            }
        }
    };
    apply(file.executed, CoverageMark::Covered);
    apply(file.partial, CoverageMark::Partial);
    apply(file.missing, CoverageMark::Missing);
    return marks;
}

double coveragePercent(int covered, int total) {
    constexpr double kHundred = 100.0;
    return total <= 0 ? -1.0 : kHundred * covered / total;
}

QList<CoverageRow> coverageTree(const CoverageReport& report, const QString& root) {
    // 每個檔案的數字加到它所有上層資料夾 / Each file's numbers are added to every folder above it.
    QMap<QString, CoverageRow> rows;
    const QDir rootDir(root);
    for (const FileCoverage& file : report.files) {
        const QString relative = rootDir.relativeFilePath(file.path);
        if (relative.count(u'/') >= kMaxDepth) {
            return {};
        }
        QStringList parts = relative.split(u'/');
        for (qsizetype depth = 0; depth < parts.size(); ++depth) {
            const QString key = parts.mid(0, depth + 1).join(u'/');
            CoverageRow& row = rows[key];
            if (rows.size() > kMaxRows) {
                return {};
            }
            row.path = key;
            row.directory = depth + 1 < parts.size();
            row.depth = static_cast<int>(depth);
            row.statements += file.statements;
            row.coveredStatements += file.coveredStatements;
            row.branches += file.branches;
            row.coveredBranches += file.coveredBranches;
        }
    }
    QList<CoverageRow> sorted = rows.values();
    // 樹狀順序：同一層資料夾在前，再依名稱 / Tree order: folders before files at each level, then by name.
    std::sort(sorted.begin(), sorted.end(), [](const CoverageRow& left, const CoverageRow& right) {
        const QStringList a = left.path.split(u'/');
        const QStringList b = right.path.split(u'/');
        for (qsizetype i = 0; i < std::min(a.size(), b.size()); ++i) {
            if (a[i] == b[i]) {
                continue;
            }
            const bool aDir = i + 1 < a.size() || left.directory;
            const bool bDir = i + 1 < b.size() || right.directory;
            if (aDir != bDir) {
                return aDir;
            }
            const int order = a[i].compare(b[i], Qt::CaseInsensitive);
            return order == 0 ? a[i] < b[i] : order < 0;
        }
        return a.size() < b.size();
    });
    return sorted;
}

namespace {

void indexRows(CoverageSnapshot& snapshot, const CoverageReport& report, const QList<CoverageRow>& rows) {
    snapshot.nodes.reserve(1 + rows.size());
    CoverageRow totals{{}, true, 0, report.statements, report.coveredStatements, report.branches, report.coveredBranches};
    snapshot.nodes.append(CoverageNode{totals});
    QList<int> parents{0};
    for (const auto& row : rows) {
        parents.resize(row.depth + 1);
        const int parent = parents.last();
        const int index = static_cast<int>(snapshot.nodes.size());
        auto& children = snapshot.nodes[parent].children;
        const int position = static_cast<int>(children.size());
        children.append(index);
        snapshot.nodes.append({row, parent, position});
        if (row.directory) {
            parents.append(index);
        }
    }
}

void buildMarks(CoverageSnapshot& snapshot, const CoverageReport& report, const std::atomic_bool& cancel) {
    int remaining = kMaxMarks;
    for (const auto& node : std::as_const(snapshot.nodes)) {
        if (cancel.load()) {
            return;
        }
        if (node.row.directory) {
            continue;
        }
        const auto path = QDir::cleanPath(QDir(snapshot.root).filePath(node.row.path));
        const auto file = report.files.constFind(path);
        if (file == report.files.cend()) {
            continue;
        }
        int lastLine = 0;
        for (const auto* lines : {&file->executed, &file->missing, &file->partial}) {
            for (const int line : *lines) {
                lastLine = std::max(lastLine, line);
            }
        }
        auto marks = coverageMarks(*file, std::min(lastLine, remaining));
        if (lastLine > marks.size()) {
            snapshot.limited = true;
        }
        remaining -= static_cast<int>(marks.size());
        if (!marks.isEmpty()) {
            snapshot.marks.insert(pathKey(path), std::move(marks));
        }
    }
}

}  // namespace

bool CoverageSnapshot::forCase(const QString& node, const QString& tree, const QString& config) const {
    return state == State::Ready && source.run > 0 && !node.isEmpty() && !tree.isEmpty() && !config.isEmpty()
           && source.node == node && source.tree == tree && source.config == config;
}

CoverageSnapshot readCoverageSnapshot(const QString& filePath, const QString& workingDirectory,
                                      const QString& projectRoot, const std::atomic_bool& cancel,
                                      const std::function<QString(const QString&)>& toLocal) {
    CoverageSnapshot result;
    QFile file(filePath);
    if (cancel.load() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto bytes = file.read(kMaxReportSize + 1);
    if (bytes.size() > kMaxReportSize) {
        result.state = CoverageSnapshot::State::TooLarge;
        return result;
    }
    const auto report = parseCoverageJson(bytes, workingDirectory, toLocal);
    if (cancel.load() || report.isEmpty()) {
        return {};
    }
    result.root = projectRoot.isEmpty() ? workingDirectory : projectRoot;
    const auto rows = coverageTree(report, result.root);
    if (rows.isEmpty()) {
        result.state = CoverageSnapshot::State::TooLarge;
        return result;
    }
    indexRows(result, report, rows);
    buildMarks(result, report, cancel);
    if (cancel.load()) {
        return {};
    }
    result.state = CoverageSnapshot::State::Ready;
    return result;
}

RunCommand withCoverage(const RunConfig& config, RunCommand command, const QString& dataFile) {
    const qsizetype optionCount = QProcess::splitCommand(config.interpreterOptions).size();
    QStringList arguments = command.arguments.mid(0, optionCount);
    arguments << QStringLiteral("-m") << QStringLiteral("coverage") << QStringLiteral("run") << QStringLiteral("--branch")
              << QStringLiteral("--data-file=") + QDir::toNativeSeparators(dataFile);
    // coverage run 接受「腳本路徑」或「-m 模組」，和 python 本身的寫法一樣
    // coverage run takes a script path or "-m module", the same as python itself.
    arguments.append(command.arguments.mid(optionCount));
    command.arguments = arguments;
    return command;
}

QStringList coverageJsonArguments(const QString& dataFile, const QString& output) {
    return {QStringLiteral("-m"), QStringLiteral("coverage"), QStringLiteral("json"),
            QStringLiteral("--data-file=") + QDir::toNativeSeparators(dataFile), QStringLiteral("-o"),
            QDir::toNativeSeparators(output), QStringLiteral("--quiet")};
}

}  // namespace je
