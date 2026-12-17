#include "core/Coverage.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>

#include <algorithm>

namespace je {

namespace {

QSet<int> lineSet(const QJsonValue& value) {
    QSet<int> lines;
    for (const QJsonValue& line : value.toArray()) {
        lines.insert(line.toInt());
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
        const int from = branch.toArray().at(0).toInt();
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

CoverageReport parseCoverageJson(const QByteArray& json, const QString& root) {
    CoverageReport report;
    const QJsonObject files = QJsonDocument::fromJson(json).object().value("files").toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        const QString path = QDir::isAbsolutePath(it.key()) ? it.key() : QDir(root).filePath(it.key());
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
    QList<CoverageMark> marks(std::max(0, lineCount), CoverageMark::None);
    for (int line = 1; line <= lineCount; ++line) {
        CoverageMark& mark = marks[line - 1];
        if (file.missing.contains(line)) {
            mark = CoverageMark::Missing;
        } else if (file.partial.contains(line)) {
            mark = CoverageMark::Partial;
        } else if (file.executed.contains(line)) {
            mark = CoverageMark::Covered;
        }
    }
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
        QStringList parts = relative.split(u'/');
        for (qsizetype depth = 0; depth < parts.size(); ++depth) {
            const QString key = parts.mid(0, depth + 1).join(u'/');
            CoverageRow& row = rows[key];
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
            return a[i].compare(b[i], Qt::CaseInsensitive) < 0;
        }
        return a.size() < b.size();
    });
    return sorted;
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
