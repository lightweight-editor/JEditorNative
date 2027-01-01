#include "core/CaseSequence.h"

#include "core/PytestResults.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace je {
namespace {

using Issue = SequenceIssue;
using Outcome = CaseOutcome;
using Stage = CaseStage;
using Result = TestCaseResult::Outcome;
using Identity = std::pair<QString, int>;

bool skipped(const CaseStep& step) {
    return step.setup == Outcome::Skipped || step.call == Outcome::Skipped || step.teardown == Outcome::Skipped;
}

Result expectedResult(const CaseStep& step) {
    if (step.setup == Outcome::Failed || step.teardown == Outcome::Failed) {
        return Result::Error;
    }
    if (step.call == Outcome::Failed) {
        return Result::Failed;
    }
    return skipped(step) ? Result::Skipped : Result::Passed;
}

Outcome outcome(QByteArrayView field) {
    if (field == "passed") return Outcome::Passed;
    if (field == "failed") return Outcome::Failed;
    if (field == "skipped") return Outcome::Skipped;
    return Outcome::Unknown;
}

int number(QByteArrayView field) {
    bool ok = false;
    const int n = field.toInt(&ok);
    return ok && n >= 0 && field == QByteArray::number(n) ? n : -1;
}

Issue recordStage(CaseStep& step, QByteArrayView stage, Outcome result) {
    if (result == Outcome::Unknown) return Issue::Invalid;
    if (stage == "setup") {
        if (step.setup != Outcome::Unknown) return Issue::Retry;
        step.setup = result;
    } else if (stage == "call") {
        if (step.setup != Outcome::Passed) return Issue::Invalid;
        if (step.call != Outcome::Unknown) return Issue::Retry;
        step.call = result;
    } else if (stage == "teardown") {
        if (step.setup == Outcome::Unknown || (step.setup == Outcome::Passed && step.call == Outcome::Unknown)) {
            return Issue::Incomplete;
        }
        if (step.teardown != Outcome::Unknown) return Issue::Retry;
        step.teardown = result;
    } else {
        return Issue::Invalid;
    }
    return Issue::None;
}

Issue readTargets(const QString& path, int count, QStringList& targets) {
    if (count < 0) return Issue::Invalid;
    if (count > CaseSequence::kMaxSteps) return Issue::TooManySteps;
    if (count == 0) return Issue::None;
    QFile file(path + QStringLiteral(".targets"));
    const QFileInfo info(file);
    if (!info.isFile() || info.isSymLink() || !file.open(QIODevice::ReadOnly)) {
        return Issue::Incomplete;
    }
    const auto data = file.read(CaseSequence::kMaxBytes + 1);
    if (data.size() > CaseSequence::kMaxBytes) return Issue::TooLarge;
    if (file.error() != QFile::NoError || !data.isValidUtf8() || data.count('\0') != count - 1) {
        return Issue::Invalid;
    }
    const auto decoded = QString::fromUtf8(data);
    if (decoded.toUtf8() != data) return Issue::Invalid;
    const auto list = decoded.split(QChar::Null);
    if (!std::all_of(list.cbegin(), list.cend(), validTestNode)) return Issue::Invalid;
    targets = list;
    return Issue::None;
}

class EventReader {
public:
    CaseSequence read(QByteArrayView rows, const QString& path, const TestReport& report, const std::atomic_bool& cancel) {
        const auto header = takeLine(rows);
        if (!header.startsWith("pytest/1\t")) {
            result_.issue = Issue::Invalid;
            return result_;
        }
        const auto targets = readTargets(path, number(header.sliced(sizeof("pytest/1\t") - 1)), result_.requested);
        result_.issue = Issue::None;
        while (!rows.isEmpty() && result_.issue == Issue::None) {
            if (cancel.load(std::memory_order_relaxed)) return {};
            const auto line = takeLine(rows);
            if (line.isNull()) {
                result_.issue = Issue::Incomplete;
            } else {
                result_.issue = event(line);
            }
        }
        const int started = static_cast<int>(result_.steps.size());
        if (result_.issue == Issue::None && (exit_ < 0 || active_ >= 0 || started != collected_.size() || !started)) {
            result_.issue = Issue::Incomplete;
        }
        if (result_.issue != Issue::None) {
            result_.issueIndex = active_ < 0 ? started : started - 1;
        }
        for (const auto& step : std::as_const(collected_)) {
            if (step.started < 0) result_.steps.append(step);
        }
        matchReport(report, started);
        if (result_.issue == Issue::None) result_.issue = targets;
        return result_;
    }

private:
    static QByteArrayView takeLine(QByteArrayView& rows) {
        const auto end = rows.indexOf('\n');
        if (end < 0) return {};
        const auto row = rows.first(end);
        rows = rows.sliced(end + 1);
        return row;
    }

    Issue collect(QByteArrayView field) {
        if (!result_.steps.isEmpty() || !field.isValidUtf8()) return Issue::Invalid;
        if (collected_.size() >= CaseSequence::kMaxSteps) return Issue::TooManySteps;
        const auto node = QString::fromUtf8(field);
        if (!validTestNode(node) || node.toUtf8() != field) return Issue::Invalid;
        collected_.append(CaseStep{node, ++occurrences_[node], static_cast<int>(collected_.size())});
        return Issue::None;
    }

    Issue event(QByteArrayView row) {
        if (exit_ >= 0) return Issue::Invalid;
        if (row == "parallel") return Issue::Parallel;
        if (row == "retry") return Issue::Retry;
        if (row == "overlap") return Issue::Overlap;
        if (row == "too-many") return Issue::TooManySteps;
        if (row == "too-large") return Issue::TooLarge;
        if (row == "deselected" && result_.steps.isEmpty()) {
            result_.deselected = true;
            return Issue::None;
        }
        const auto sep = row.indexOf('\t');
        if (sep < 1) return Issue::Invalid;
        const auto kind = row.first(sep);
        const auto payload = row.sliced(sep + 1);
        if (kind == "collect") return collect(payload);
        const auto split = payload.indexOf('\t');
        const int index = number(split < 0 ? payload : payload.first(split));
        if (index < 0) return Issue::Invalid;
        if (kind == "end" && split < 0) {
            exit_ = index;
            return exit_ <= 1 ? Issue::None : Issue::Incomplete;
        }
        if (index >= collected_.size()) return Issue::Invalid;
        if (kind == "start" && split < 0) {
            if (active_ >= 0) return Issue::Overlap;
            auto& step = collected_[index];
            if (step.started >= 0) return Issue::Retry;
            step.started = static_cast<int>(result_.steps.size());
            result_.steps.append(step);
            active_ = index;
            return Issue::None;
        }
        if (active_ < 0) return Issue::Invalid;
        if (active_ != index) return Issue::Overlap;
        auto& step = result_.steps.last();
        if (kind == "finish" && split < 0) {
            if (step.teardown == Outcome::Unknown) return Issue::Incomplete;
            step.finished = step.started;
            active_ = -1;
            return Issue::None;
        }
        return split < 0 ? Issue::Invalid : recordStage(step, kind, outcome(payload.sliced(split + 1)));
    }

    void matchReport(const TestReport& report, int started) {
        int index = 0;
        while (index < started && index < report.cases.size()) {
            auto& step = result_.steps[index];
            const auto& test = report.cases.at(index);
            if (step.node != test.nodeId || step.teardown == Outcome::Unknown || test.outcome != expectedResult(step)) break;
            step.reportIndex = index++;
        }
        const bool failures = report.summary.failed || report.summary.errors;
        if (result_.issue == Issue::None && (report.state != TestReport::State::Complete || index != started
                                            || index != report.cases.size() || failures != (exit_ == 1))) {
            result_.issue = Issue::ReportMismatch;
            result_.issueIndex = index;
        }
    }

    CaseSequence result_;
    QList<CaseStep> collected_;
    QHash<QString, int> occurrences_;
    int active_ = -1;
    int exit_ = -1;
};

}  // namespace

CaseSequence readCaseSequence(const QString& path, const TestReport& report, const std::atomic_bool& cancel) {
    QFile file(path + QStringLiteral(".root.events"));
    const QFileInfo info(file);
    if (!info.exists()) return {};
    if (!info.isFile() || info.isSymLink() || !file.open(QIODevice::ReadOnly)) return {{}, {}, Issue::Invalid};
    const auto data = file.read(CaseSequence::kMaxBytes + 1);
    if (data.size() > CaseSequence::kMaxBytes) return {{}, {}, Issue::TooLarge};
    if (file.error() != QFile::NoError) return {{}, {}, Issue::Incomplete};
    return EventReader{}.read(data, path, report, cancel);
}

CaseStage CaseStep::failureStage() const {
    if (setup == Outcome::Failed) return Stage::Setup;
    if (call == Outcome::Failed) return Stage::Call;
    if (teardown == Outcome::Failed) return Stage::Teardown;
    return Stage::None;
}

bool CaseStep::passed() const {
    return setup == Outcome::Passed && call == Outcome::Passed && teardown == Outcome::Passed;
}

bool CaseSequence::complete() const {
    return issue == Issue::None && !steps.isEmpty() && steps.size() <= kMaxSteps;
}

int CaseSequence::firstMismatch() const {
    if (requested.isEmpty()) return -1;
    int index = 0;
    while (index < steps.size() && index < requested.size()) {
        if (steps.at(index).started < 0 || requested.at(index) != steps.at(index).node) return index;
        ++index;
    }
    return steps.size() == requested.size() ? -1 : index;
}

bool CaseSequence::reliable() const {
    if (!complete() || firstMismatch() >= 0) return false;
    for (int i = 0; i < steps.size(); ++i) {
        const auto& step = steps.at(i);
        if (step.started != i || step.finished != i || step.reportIndex != i || skipped(step)
            || step.setup == Outcome::Unknown || step.teardown == Outcome::Unknown
            || (step.setup == Outcome::Passed && step.call == Outcome::Unknown)
            || (step.setup == Outcome::Failed && step.call != Outcome::Unknown)) {
            return false;
        }
    }
    return true;
}

QStringList CaseSequence::actual() const {
    QStringList actual;
    for (const auto& step : steps) {
        if (step.started >= 0) actual.append(step.node);
    }
    return actual;
}

namespace {

Identity identity(const CaseStep& step) {
    return {step.node, step.occurrence};
}

void firstDifference(const QList<CaseStep>& before, const QList<CaseStep>& after, SequenceComparison& diff) {
    const auto common = std::min(before.size(), after.size());
    for (int i = 0; i < common; ++i) {
        const auto& a = before.at(i);
        const auto& b = after.at(i);
        if (identity(a) != identity(b) || a.started != b.started) {
            diff.firstDivergence = i;
            return;
        }
        if (a.setup != b.setup) diff.stage = Stage::Setup;
        else if (a.call != b.call) diff.stage = Stage::Call;
        else if (a.teardown != b.teardown) diff.stage = Stage::Teardown;
        if (diff.stage != Stage::None || a.finished != b.finished) {
            diff.firstDivergence = i;
            return;
        }
    }
    if (before.size() != after.size()) diff.firstDivergence = static_cast<int>(common);
}

void comparePrefix(const CaseSequence& before, const CaseSequence& after, int left, int right, SequenceComparison& diff) {
    QSet<Identity> remaining;
    for (int i = 0; i < left && before.steps.at(i).started >= 0; ++i) {
        remaining.insert(identity(before.steps.at(i)));
    }
    QList<int> sharedIndices;
    for (int i = 0; i < right && after.steps.at(i).started >= 0; ++i) {
        if (remaining.remove(identity(after.steps.at(i)))) sharedIndices.append(i);
        else diff.added.append(i);
    }
    int rank = 0;
    for (int i = 0; i < left && before.steps.at(i).started >= 0; ++i) {
        const auto key = identity(before.steps.at(i));
        if (remaining.contains(key)) {
            diff.missing.append(i);
        } else if (rank < sharedIndices.size()) {
            const int next = sharedIndices.at(rank++);
            if (identity(after.steps.at(next)) != key) diff.moved.append(next);
        }
    }
}

}  // namespace

SequenceComparison compareSequences(const CaseSequence& before, const CaseSequence& after, int beforeTarget, int afterTarget) {
    SequenceComparison diff;
    firstDifference(before.steps, after.steps, diff);
    const int left = beforeTarget == -1 ? static_cast<int>(before.steps.size()) - 1 : beforeTarget;
    const int right = afterTarget == -1 ? static_cast<int>(after.steps.size()) - 1 : afterTarget;
    if (left < 0 || left >= before.steps.size() || right < 0 || right >= after.steps.size()) return diff;
    const auto& target = after.steps.at(right);
    const bool same = identity(before.steps.at(left)) == identity(target);
    const bool all = !same && beforeTarget == -1 && afterTarget == -1;
    comparePrefix(before, after, left + int(all), right + int(all), diff);
    diff.comparable = same && before.reliable() && after.reliable();
    if (diff.comparable) diff.target = target.passed() ? Outcome::Passed : Outcome::Failed;
    return diff;
}

QString sequenceIssueText(SequenceIssue issue) {
    switch (issue) {
    case Issue::None: return {};
    case Issue::NoEvents: return QCoreApplication::translate("CaseSequence", "No pytest events were recorded");
    case Issue::TooManySteps: return QCoreApplication::translate("CaseSequence", "The run exceeded 5,000 cases");
    case Issue::TooLarge: return QCoreApplication::translate("CaseSequence", "The event log exceeded 4 MiB");
    case Issue::Invalid: return QCoreApplication::translate("CaseSequence", "Invalid pytest event or stage");
    case Issue::Incomplete: return QCoreApplication::translate("CaseSequence", "Missing events or early exit");
    case Issue::Overlap: return QCoreApplication::translate("CaseSequence", "Test steps overlapped");
    case Issue::Retry: return QCoreApplication::translate("CaseSequence", "Retry or duplicate event");
    case Issue::Parallel: return QCoreApplication::translate("CaseSequence", "Parallel runs have no verified order");
    case Issue::ReportMismatch: return QCoreApplication::translate("CaseSequence", "JUnit report and pytest events disagree");
    }
    return {};
}

}  // namespace je
