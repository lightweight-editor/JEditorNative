#include "core/AgentHandoff.h"

#include "core/AnsiText.h"
#include "core/AssistantBackends.h"
#include "core/MergeConflicts.h"
#include "core/PytestResults.h"
#include "core/ReviewComments.h"
#include "core/TerminalKeys.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>

#include <algorithm>

namespace je {

namespace {

QString scopePath(const QString& rule) {
    return rule.startsWith(u'!') ? rule.mid(1) : rule;
}

bool coversPath(const QString& rule, const QString& path) {
    return rule == path || (rule.endsWith(u'/') && path.startsWith(rule));
}

}  // namespace

bool validScopePath(const QString& rule) {
    const QString path = scopePath(rule);
    if (path.isEmpty() || path.startsWith(u'!') || path.startsWith(u'/') || path.contains(u':') || path.contains(u'\\') ||
        path.contains(QStringLiteral("//")) || path.contains(QChar::Null)) {
        return false;
    }
    const auto pieces = path.split(u'/');
    return !pieces.contains(QStringLiteral(".")) && !pieces.contains(QStringLiteral("..")) && terminalPasteText(rule, true) == rule;
}

QStringList scopeIntersections(const QStringList& first, const QStringList& second) {
    QStringList common;
    for (const auto& left : first) {
        const auto a = scopePath(left);
        for (const auto& right : second) {
            const auto b = scopePath(right);
            if (coversPath(a, b)) {
                common.append(b);
            } else if (coversPath(b, a)) {
                common.append(a);
            }
        }
    }
    common.removeDuplicates();
    return common;
}

bool HandoffReceipt::activeCriterion(int index) const {
    return index >= 0 && index < criteria.size() && (!remaining || remaining->criteria.contains(index));
}

void HandoffReceipt::decide(HandoffDecision choice, const QString& tree, int revision, const QList<int>& checked) {
    recheck = false;
    decision = choice;
    decidedAt = QDateTime::currentDateTime();
    decidedTree = tree;
    decidedInspection = inspected;
    decidedRevision = revision;
    checkedCriteria = checked;
}

bool HandoffReceipt::acceptedFor(const QString& tree, int revision) const {
    return !missingPoint && !recheck && decision == HandoffDecision::Accepted && !tree.isEmpty() &&
           tree == decidedTree && revision == decidedRevision &&
           inspected.tree == tree && inspected.unseen == 0 && inspected == decidedInspection;
}

bool HandoffHistory::checkSources(const QList<Checkpoint>& available) {
    bool changed = false;
    for (auto& receipt : receipts_) {
        const bool missing = receipt.point && !available.contains(*receipt.point);
        changed |= receipt.missingPoint != missing;
        receipt.missingPoint = missing;
    }
    return changed;
}

HandoffReceipt* HandoffHistory::entry(int number) {
    auto it = receipts_.find(number);
    return it == receipts_.end() ? nullptr : &it.value();
}

QList<HandoffReceipt> HandoffHistory::retained() const {
    auto result = receipts_.values();
    std::reverse(result.begin(), result.end());
    return result;
}

QList<HandoffReceipt> HandoffHistory::recent() const {
    return retained().mid(0, kCapacity);
}

bool HandoffHistory::rememberReview(int number, const QString& tree, const QDateTime& when) {
    auto* item = entry(number);
    if (!item || tree.isEmpty() || !when.isValid()) {
        return false;
    }
    item->confirmedTree = tree;
    item->confirmedAt = when;
    return true;
}

QList<int> HandoffHistory::children(int number) const {
    QList<int> result;
    for (const auto& item : retained()) {
        if (item.source == number) {
            result.append(item.number);
        }
    }
    return result;
}

const HandoffReceipt* HandoffHistory::find(int number) const {
    const auto it = receipts_.constFind(number);
    return it == receipts_.cend() ? nullptr : &it.value();
}

bool HandoffHistory::select(int number) {
    if (!find(number)) {
        return false;
    }
    selected_ = number;
    return true;
}

int HandoffHistory::record(HandoffReceipt receipt) {
    return recordAndReconcile(std::move(receipt), pins_.values()).value(0);
}

QList<int> HandoffHistory::recordAndReconcile(HandoffReceipt receipt, QList<int> assignments, int part) {
    selected_ = next_++;
    receipt.number = selected_;
    receipts_.insert(selected_, std::move(receipt));
    if (part >= 0 && part < assignments.size()) {
        assignments[part] = selected_;
    }
    return reconcile(assignments);
}

QList<int> HandoffHistory::releasedBy(const QList<int>& assignments, bool posting) const {
    QList<int> result;
    const auto keep = assignments.mid(0, kCapacity);
    const int oldest = next_ - kCapacity + int(posting);
    for (auto it = receipts_.cbegin(); it != receipts_.cend() && it.key() < oldest; ++it) {
        if (!keep.contains(it.key())) {
            result << it.key();
        }
    }
    return result;
}

QList<int> HandoffHistory::reconcile(const QList<int>& assignments) {
    pins_.clear();
    for (int number : assignments.mid(0, kCapacity)) {
        if (find(number)) {
            pins_.insert(number);
        }
    }
    const auto released = releasedBy(assignments);
    for (int number : released) {
        receipts_.remove(number);
    }
    if (!find(selected_)) {
        selected_ = receipts_.isEmpty() ? 0 : receipts_.lastKey();
    }
    return released;
}

QString HandoffItem::text() const {
    QString result = external ? othersWroteThis() + u'\n' : QString();
    result += title;
    if (!body.isEmpty()) {
        result += u'\n' + body;
    }
    return result;
}

void HandoffDraft::addComment(const ReviewComment& comment) {
    if (comment.handled || std::any_of(items.cbegin(), items.cend(), [&](const auto& item) { return item.kind == HandoffItem::Kind::Comment && item.commentId == comment.id; })) {
        return;
    }
    HandoffItem item{HandoffItem::Kind::Comment, QStringLiteral("#%1 %2").arg(comment.id).arg(commentPlace(comment)), comment.text};
    item.commentId = comment.id;
    item.external = !comment.source.isEmpty();
    items.append(item);
}

bool HandoffDraft::addFailure(int run, const TestCaseResult& test) {
    if (purpose == HandoffPurpose::Return || run <= 0 || (session && session != run) || !appendFailure(test)) {
        return false;
    }
    session = run;
    return true;
}

void HandoffDraft::addRetestFailure(const TestCaseResult& test) {
    if (purpose == HandoffPurpose::Return) {
        appendFailure(test);
    }
}

bool HandoffDraft::appendFailure(const TestCaseResult& test) {
    if (test.nodeId.isEmpty() || (test.outcome != TestCaseResult::Outcome::Failed && test.outcome != TestCaseResult::Outcome::Error)) {
        return false;
    }
    if (!std::any_of(items.cbegin(), items.cend(), [&](const auto& item) { return item.kind == HandoffItem::Kind::Failure && item.nodeId == test.nodeId; })) {
        const auto type = test.outcome == TestCaseResult::Outcome::Error ? QStringLiteral("ERROR ") : QStringLiteral("FAILED ");
        items.append({HandoffItem::Kind::Failure, type + test.nodeId, test.message, 0, test.nodeId});
    }
    return true;
}

QString HandoffDraft::preview() const {
    QStringList parts;
    if (!goal.trimmed().isEmpty()) {
        parts.append(goal);
    }
    for (const auto& item : items) {
        if (item.included) {
            parts.append(item.text());
        }
    }
    return terminalPasteText(parts.join(QStringLiteral("\n\n")), true);
}

QString HandoffDraft::exceedsLimit(qsizetype bytes) const {
    const QString first = goal.trimmed().isEmpty() ? QString() : goal;
    bytes -= terminalPasteBytes(first, true).size();
    if (bytes < 0) {
        return QCoreApplication::translate("AgentHandoff", "Goal");
    }
    bool separator = !first.isEmpty();
    for (const auto& item : items) {
        if (item.included) {
            bytes -= terminalPasteText(item.text(), true).toUtf8().size() + (separator ? 2 : 0);
            if (bytes < 0) {
                return item.title;
            }
            separator = true;
        }
    }
    return {};
}

QStringList HandoffDraft::testIds() const {
    QStringList ids;
    for (const auto& item : items) {
        if (item.included && item.kind == HandoffItem::Kind::Failure) {
            ids.append(item.nodeId);
        }
    }
    return ids;
}

QList<int> HandoffDraft::commentIds() const {
    QList<int> ids;
    for (const auto& item : items) {
        if (item.included && item.kind == HandoffItem::Kind::Comment) {
            ids.append(item.commentId);
        }
    }
    return ids;
}

bool HandoffDraft::includes(HandoffItem::Kind kind) const {
    return std::any_of(items.cbegin(), items.cend(), [kind](const auto& item) { return item.kind == kind && item.included; });
}

QStringList HandoffDraft::scope() const {
    QStringList paths;
    for (const auto& item : items) {
        if (item.included && item.kind == HandoffItem::Kind::Scope) {
            paths.append(item.body);
        }
    }
    return paths;
}

QList<HandoffCriterion> HandoffDraft::criteria() const {
    QList<HandoffCriterion> result;
    for (const auto& item : items) {
        if (item.included && item.kind == HandoffItem::Kind::Criterion) {
            result.append({item.body, item.commentId, item.nodeId});
        }
    }
    return result;
}

namespace {

constexpr qsizetype kMaxOutput = 8000;
constexpr qsizetype kMaxListedFiles = 50;
constexpr qint64 kMaxNameBytes = 4096;
constexpr char kBranchPrefix[] = "refs/heads/";

QString fileList(const QStringList& lines) {
    QString text;
    for (const QString& line : lines.first(std::min(lines.size(), kMaxListedFiles))) {
        text += QStringLiteral("- ") + line + u'\n';
    }
    return lines.size() > kMaxListedFiles ? text + QStringLiteral("… and %1 more\n").arg(lines.size() - kMaxListedFiles) : text;
}

/// 「1a2b3c4 標題」/ "1a2b3c4 subject".
QString commitLine(const GitContext& context, const QString& commit) {
    return QString::fromUtf8(runGitWorker(context, {"log", "-1", "--format=%h %s", commit, "--"}).data).trimmed();
}

QString named(const QString& name, const QString& commit) {
    return name.isEmpty() ? commit : name + QStringLiteral(" (") + commit + u')';
}

/// rebase 把分支的名稱寫在這裡，因為這段時間 HEAD 不在任何分支上 / A rebase writes the branch's name here, as HEAD is on no branch meanwhile.
QString rebasedBranch(const QString& gitDir) {
    for (const char* name : {"/rebase-merge/head-name", "/rebase-apply/head-name"}) {
        QFile file(gitDir + QLatin1StringView(name));
        if (file.open(QIODevice::ReadOnly)) {
            const QString branch = QString::fromUtf8(file.read(kMaxNameBytes)).trimmed();
            return branch.startsWith(QLatin1StringView(kBranchPrefix)) ? branch.sliced(static_cast<qsizetype>(qstrlen(kBranchPrefix))) : QString();
        }
    }
    return {};
}

QString sideText(const ConflictSides& sides) {
    const auto word = [](ConflictChange change) {
        return change == ConflictChange::Added ? QStringLiteral("added") : change == ConflictChange::Deleted ? QStringLiteral("deleted") : QStringLiteral("changed");
    };
    const QString yours = word(sides.yours);
    const QString theirs = word(sides.theirs);
    return yours == theirs ? yours + QStringLiteral(" on both sides") : yours + QStringLiteral(" in ours, ") + theirs + QStringLiteral(" in theirs");
}

QString operationText(const ConflictOrigin& origin) {
    switch (origin.operation) {
    case GitOperation::Merge: return QStringLiteral("Merging %1 into %2 stopped at conflicts").arg(origin.theirs, origin.yours);
    case GitOperation::Rebase: return QStringLiteral("Rebasing stopped at conflicts while it applied %1 on top of %2").arg(origin.theirs, origin.yours);
    case GitOperation::CherryPick: return QStringLiteral("Cherry-picking %1 onto %2 stopped at conflicts").arg(origin.theirs, origin.yours);
    case GitOperation::Revert: return QStringLiteral("Reverting %1 on %2 stopped at conflicts").arg(origin.theirs, origin.yours);
    case GitOperation::None: break;
    }
    return QStringLiteral("Bringing back saved changes on %1 left conflicts").arg(origin.yours);
}

QString severityWord(DiagnosticSeverity severity) {
    switch (severity) {
    case DiagnosticSeverity::Error: return QStringLiteral("error");
    case DiagnosticSeverity::Warning: return QStringLiteral("warning");
    case DiagnosticSeverity::Information: return QStringLiteral("info");
    case DiagnosticSeverity::Hint: break;
    }
    return QStringLiteral("hint");
}

}  // namespace

QString problemsText(const ProblemsByFile& problems, const QString& root, int limit) {
    QStringList files = problems.keys();
    files.sort();
    QStringList lines;
    int count = 0;
    for (const QString& file : std::as_const(files)) {
        QList<Diagnostic> sorted = problems.value(file);
        std::stable_sort(sorted.begin(), sorted.end(), [](const Diagnostic& a, const Diagnostic& b) { return a.range.start.line < b.range.start.line; });
        for (const Diagnostic& problem : std::as_const(sorted)) {
            if (++count > limit) {
                continue;
            }
            const QString cell = problem.notebookCell < 0 ? QString() : QStringLiteral(" cell %1").arg(problem.notebookCell + 1);
            const QString origin = QStringList{problem.source, problem.code}.join(u' ').trimmed();
            lines.append(QStringLiteral("%1%2:%3:%4 %5: %6")
                             .arg(QDir(root).relativeFilePath(file), cell).arg(problem.range.start.line + 1).arg(problem.range.start.character + 1)
                             .arg(severityWord(problem.severity), problem.message.simplified())
                         + (origin.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(origin)));
        }
    }
    if (count > limit) {
        lines.append(QStringLiteral("… and %1 more").arg(count - limit));
    }
    return lines.join(u'\n');
}

QString failedCommitText(const GitCommitRequest& request, const QString& output) {
    QStringList files;
    for (const GitSelection& file : request.files) {
        files.append(file.hunks.isEmpty() ? file.path : file.path + QStringLiteral(" (only some of its changes)"));
    }
    AnsiParser parser;
    QString shown = cliPlainText(parser, output).trimmed();
    if (shown.size() > kMaxOutput) {
        // 失敗的原因多半在最後 / The reason is most often at the end.
        const qsizetype start = shown.indexOf(u'\n', shown.size() - kMaxOutput);
        shown = QStringLiteral("…\n") + shown.sliced(start < 0 ? shown.size() - kMaxOutput : start + 1);
    }
    return QStringLiteral("This commit was refused: %1\n\n").arg(request.message.section(u'\n', 0, 0))
           + (files.isEmpty() ? QString() : QStringLiteral("Files in it:\n") + fileList(files) + u'\n') + QStringLiteral("Output:\n") + shown
           + QStringLiteral("\n\nPlease fix the cause in the files. I will commit again myself.\n");
}

ConflictOrigin readConflictOrigin(const GitContext& context) {
    const GitSnapshot snapshot = readGitSnapshot(context);
    ConflictOrigin origin{snapshot.operation, named(snapshot.status.branch, commitLine(context, QStringLiteral("HEAD"))), {}};
    switch (snapshot.operation) {
    case GitOperation::Merge: {
        const GitOutput name = runGitWorker(context, {"name-rev", "--name-only", "--no-undefined", "--refs=refs/heads/*", "--refs=refs/remotes/*", "MERGE_HEAD"});
        origin.theirs = named(QString::fromUtf8(name.data).trimmed(), commitLine(context, QStringLiteral("MERGE_HEAD")));
        break;
    }
    case GitOperation::Rebase:
        origin.theirs = named(rebasedBranch(context.gitDir), commitLine(context, QStringLiteral("REBASE_HEAD")));
        break;
    case GitOperation::CherryPick:
        origin.theirs = commitLine(context, QStringLiteral("CHERRY_PICK_HEAD"));
        break;
    case GitOperation::Revert:
        origin.theirs = commitLine(context, QStringLiteral("REVERT_HEAD"));
        break;
    case GitOperation::None:
        break;
    }
    return origin;
}

QString conflictsText(const QList<GitFileStatus>& files, const ConflictOrigin& origin) {
    QStringList lines;
    for (const GitFileStatus& file : files) {
        if (file.conflicted) {
            lines.append(file.path + QStringLiteral(": ") + sideText(conflictSides(file.index, file.worktree)));
        }
    }
    if (lines.isEmpty()) {
        return {};
    }
    // rebase 時的「ours」是新的底，和一般的直覺相反，所以寫清楚 / In a rebase "ours" is the new base, against what one expects, so it is spelled out.
    const QString theirs = origin.theirs.isEmpty() ? QStringLiteral("the saved changes") : origin.theirs;
    return operationText(origin) + QStringLiteral(" in these files:\n") + fileList(lines) + QStringLiteral("\nOurs (after <<<<<<<) is %1.\nTheirs (before >>>>>>>) is %2.\n\n").arg(origin.yours, theirs)
           + QStringLiteral("Please resolve them in the files and keep what both sides meant. I will check the result and continue myself.\n");
}

}  // namespace je
