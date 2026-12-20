#include "core/GitRebase.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>

#include <array>
#include <utility>

namespace je {

namespace {

// 欄位以 0x1f 分隔，提交之間由 -z 以 NUL 分隔：提交訊息裡的換行與 Tab 都不會打亂解析
// Fields are separated by 0x1f and commits by NUL (-z), so line breaks and tabs in messages cannot confuse the parse.
constexpr char kFieldSeparator = '\x1f';
constexpr int kLogFields = 5;
constexpr int kShortHashLength = 7;

// GIT_SEQUENCE_EDITOR 經由 git 的 sh 執行，後面會接上 "$@"（git 的待辦清單路徑）。只用 shell 內建指令
// 把我們準備的檔案抄過去：不依賴 PATH 上有 cp，路徑也經由環境變數傳入，完全不必替路徑加引號。
// GIT_SEQUENCE_EDITOR runs through git's sh with "$@" (the path of git's todo) appended. Only shell builtins copy
// our prepared file over it: nothing depends on cp being on PATH, and the path arrives through an environment
// variable, so it never needs quoting.
constexpr char kSequenceEditor[] =
    "jeditor_todo() { while IFS= read -r line; do printf '%s\\n' \"$line\"; done <\"$JEDITOR_REBASE_TODO\" >\"$1\"; }; "
    "jeditor_todo";
constexpr char kTodoVariable[] = "JEDITOR_REBASE_TODO";
constexpr char kTodoFile[] = "git-rebase-todo";

bool joinsGroup(RebaseAction action) {
    return action == RebaseAction::Squash || action == RebaseAction::Fixup;
}

// exec 行在停下再繼續時由另一個 git 行程執行，那時沒有我們的環境變數；所以由 git 自己找出訊息檔的位置，
// 指令裡不出現任何路徑。
// After a stop, exec lines run in a later git process that lacks our environment variables, so git itself locates
// the message file and no path ever appears in the command.
QString amendLine(qsizetype number) {
    return QStringLiteral("exec git commit --amend --no-verify --allow-empty --quiet -F "
                          "\"$(git rev-parse --git-path %1/message-%2)\"")
        .arg(QLatin1StringView(kRebaseFolder))
        .arg(number);
}

bool writeText(const QString& path, const QString& text) {
    QSaveFile file(path);
    const QByteArray bytes = text.toUtf8();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

// 下一個不是 drop 的列是否加入同一組 / Whether the next row that is not a drop joins this group.
bool groupContinuesAfter(const QList<RebaseEntry>& plan, qsizetype row) {
    for (qsizetype next = row + 1; next < plan.size(); ++next) {
        if (plan[next].action != RebaseAction::Drop) {
            return joinsGroup(plan[next].action);
        }
    }
    return false;
}

QSet<QString> unpushedCommits(const GitContext& context, const QString& upstream) {
    QStringList arguments{QStringLiteral("rev-list"), QStringLiteral("HEAD")};
    if (!upstream.isEmpty()) {
        arguments.append(QStringLiteral("^") + upstream);
    }
    arguments << QStringLiteral("--not") << QStringLiteral("--remotes");
    const auto result = runGitWorker(context, arguments);
    QSet<QString> hashes;
    for (const QByteArray& line : result.data.split('\n')) {
        if (!line.trimmed().isEmpty()) {
            hashes.insert(QString::fromLatin1(line.trimmed()));
        }
    }
    return hashes;
}

// 把上游換成提交編號：使用者輸入的名稱絕不能被 git 當成選項 / Resolve the upstream to a commit id, so a name the user
// typed can never be read by git as an option.
QString resolveCommit(const GitContext& context, const QString& name, QString* error) {
    const QString trimmed = name.trimmed();
    const auto result = trimmed.startsWith(u'-')
        ? GitOutput{}
        : runGitWorker(context, {QStringLiteral("rev-parse"), QStringLiteral("--verify"), QStringLiteral("--quiet"),
                                 trimmed + QStringLiteral("^{commit}")});
    const QString hash = QString::fromLatin1(result.data).trimmed();
    if (!result.ok || hash.isEmpty()) {
        *error = QCoreApplication::translate("GitRebase", "Unknown branch or commit: %1").arg(trimmed);
        return {};
    }
    return hash;
}

}  // namespace

QString rebaseActionName(RebaseAction action) {
    static const std::array<const char*, 6> names{"pick", "reword", "edit", "squash", "fixup", "drop"};
    return QString::fromLatin1(names.at(static_cast<std::size_t>(action)));
}

bool parseRebaseAction(const QString& word, RebaseAction* action) {
    static const std::array<std::pair<RebaseAction, char>, 6> actions{{{RebaseAction::Pick, 'p'},
                                                                        {RebaseAction::Reword, 'r'},
                                                                        {RebaseAction::Edit, 'e'},
                                                                        {RebaseAction::Squash, 's'},
                                                                        {RebaseAction::Fixup, 'f'},
                                                                        {RebaseAction::Drop, 'd'}}};
    for (const auto& [candidate, letter] : actions) {
        if (word == rebaseActionName(candidate) || word == QString(QLatin1Char(letter))) {
            *action = candidate;
            return true;
        }
    }
    return false;
}

QString rebaseLogFormat() {
    return QStringLiteral("--format=%H%x1f%h%x1f%an%x1f%at%x1f%B");
}

QList<RebaseEntry> parseRebaseLog(const QByteArray& output) {
    QList<RebaseEntry> entries;
    for (const QByteArray& record : output.split('\0')) {
        const QList<QByteArray> fields = record.split(kFieldSeparator);
        if (fields.size() < kLogFields) {
            continue;
        }
        RebaseEntry entry;
        entry.hash = QString::fromLatin1(fields[0]).trimmed();
        entry.shortHash = QString::fromLatin1(fields[1]).trimmed();
        entry.author = QString::fromUtf8(fields[2]);
        entry.time = fields[3].toLongLong();
        // 訊息本身可能含有分隔字元，剩下的欄位都屬於它 / The message may contain the separator itself; the rest is all its.
        entry.message = QString::fromUtf8(fields.mid(kLogFields - 1).join(kFieldSeparator)).trimmed();
        entry.subject = entry.message.section(u'\n', 0, 0).trimmed();
        if (entry.shortHash.isEmpty()) {
            entry.shortHash = entry.hash.left(kShortHashLength);
        }
        if (!entry.hash.isEmpty()) {
            entries.append(entry);
        }
    }
    return entries;
}

QString upstreamOfCommit(const GitContext& context, const QString& hash, QString* error) {
    const QString commit = resolveCommit(context, hash, error);
    if (commit.isEmpty()) {
        return {};
    }
    if (!runGitWorker(context, {QStringLiteral("merge-base"), QStringLiteral("--is-ancestor"), commit, QStringLiteral("HEAD")}).ok) {
        *error = QCoreApplication::translate("GitRebase", "The commit is not in the history of the current branch.");
        return {};
    }
    const auto parents = runGitWorker(context, {QStringLiteral("rev-list"), QStringLiteral("--parents"), QStringLiteral("-n"),
                                                QStringLiteral("1"), commit});
    const QStringList words = QString::fromLatin1(parents.data).split(u' ', Qt::SkipEmptyParts);
    if (!parents.ok || words.isEmpty()) {
        *error = parents.error;
        return {};
    }
    if (words.size() > 2) {
        *error = QCoreApplication::translate("GitRebase", "Rebasing merge commits is not supported.");
        return {};
    }
    return words.size() == 2 ? words[1].trimmed() : QString();
}

RebaseRange readRebaseRange(const GitContext& context, const QString& upstream) {
    RebaseRange range;
    if (!upstream.isEmpty()) {
        range.upstream = resolveCommit(context, upstream, &range.error);
        if (range.upstream.isEmpty()) {
            return range;
        }
    }
    QStringList log{QStringLiteral("-c"), QStringLiteral("core.quotepath=false"), QStringLiteral("log"), QStringLiteral("-z"),
                    QStringLiteral("--reverse"), QStringLiteral("--topo-order"), QStringLiteral("--no-merges"), rebaseLogFormat()};
    QStringList merges{QStringLiteral("rev-list"), QStringLiteral("--merges"), QStringLiteral("--count"), QStringLiteral("HEAD")};
    if (range.upstream.isEmpty()) {
        log.append(QStringLiteral("HEAD"));
    } else {
        // 和 git rebase 一樣略過上游已經有的相同修改 / Like git rebase, leave out changes the upstream already has.
        log << QStringLiteral("--right-only") << QStringLiteral("--cherry-pick") << range.upstream + QStringLiteral("...HEAD");
        merges.append(QStringLiteral("^") + range.upstream);
    }
    const auto commits = runGitWorker(context, log);
    if (!commits.ok) {
        range.error = commits.error;
        return range;
    }
    range.entries = parseRebaseLog(commits.data);
    range.hasMerges = QString::fromLatin1(runGitWorker(context, merges).data).trimmed().toInt() > 0;
    const QSet<QString> unpushed = unpushedCommits(context, range.upstream);
    for (RebaseEntry& entry : range.entries) {
        entry.pushed = !unpushed.contains(entry.hash);
    }
    const auto status = runGitWorker(context, {QStringLiteral("status"), QStringLiteral("--porcelain"),
                                               QStringLiteral("--untracked-files=no"), QStringLiteral("-z")});
    range.dirty = status.ok && !status.data.isEmpty();
    return range;
}

int rebaseGroupHead(const QList<RebaseEntry>& plan, int row) {
    for (int index = row; index >= 0 && index < plan.size(); --index) {
        const RebaseAction action = plan[index].action;
        if (!joinsGroup(action) && action != RebaseAction::Drop) {
            return index;
        }
    }
    return -1;
}

bool rebaseGroupHasSquash(const QList<RebaseEntry>& plan, int head) {
    for (qsizetype row = head + 1; row < plan.size(); ++row) {
        const RebaseAction action = plan[row].action;
        if (action == RebaseAction::Squash) {
            return true;
        }
        if (!joinsGroup(action) && action != RebaseAction::Drop) {
            break;
        }
    }
    return false;
}

QString defaultSquashMessage(const QList<RebaseEntry>& plan, int head) {
    if (head < 0 || head >= plan.size()) {
        return {};
    }
    QStringList parts{plan[head].message.trimmed()};
    for (qsizetype row = head + 1; row < plan.size(); ++row) {
        const RebaseAction action = plan[row].action;
        if (action == RebaseAction::Squash) {
            parts.append(plan[row].message.trimmed());
        } else if (!joinsGroup(action) && action != RebaseAction::Drop) {
            break;
        }
    }
    return parts.join(QStringLiteral("\n\n"));
}

QString rebaseGroupMessage(const QList<RebaseEntry>& plan, int head) {
    if (head < 0 || head >= plan.size()) {
        return {};
    }
    const RebaseEntry& entry = plan[head];
    const bool squash = rebaseGroupHasSquash(plan, head);
    if (entry.action != RebaseAction::Reword && !squash) {
        return {};
    }
    const QString edited = entry.newMessage.trimmed();
    if (squash) {
        // reword 預先填入的原訊息不算修改，否則會蓋掉要合併進來的訊息
        // The original message a reword was prefilled with is no edit; it must not hide the squashed messages.
        return edited.isEmpty() || edited == entry.message.trimmed() ? defaultSquashMessage(plan, head) : edited;
    }
    return edited == entry.message.trimmed() ? QString() : edited;
}

QString validateRebasePlan(const QList<RebaseEntry>& plan) {
    for (int row = 0; row < plan.size(); ++row) {
        const RebaseEntry& entry = plan[row];
        if (joinsGroup(entry.action) && rebaseGroupHead(plan, row) < 0) {
            return QCoreApplication::translate("GitRebase", "%1 cannot be squashed or fixed up: there is no earlier commit "
                                                            "to join.")
                .arg(entry.shortHash);
        }
        if ((entry.action == RebaseAction::Reword || rebaseGroupHasSquash(plan, row)) &&
            rebaseGroupHead(plan, row) == row && !entry.newMessage.isNull() && entry.newMessage.trimmed().isEmpty()) {
            return QCoreApplication::translate("GitRebase", "The new message of %1 is empty.").arg(entry.shortHash);
        }
    }
    return {};
}

bool isUnchangedRebasePlan(const QList<RebaseEntry>& plan, const QList<RebaseEntry>& original) {
    if (plan.size() != original.size()) {
        return false;
    }
    for (qsizetype row = 0; row < plan.size(); ++row) {
        if (plan[row].hash != original[row].hash || plan[row].action != RebaseAction::Pick) {
            return false;
        }
    }
    return true;
}

QList<RebaseEntry> presetRebasePlan(QList<RebaseEntry> plan, const QSet<QString>& selected, RebaseAction action) {
    if (action != RebaseAction::Squash) {
        for (RebaseEntry& entry : plan) {
            if (selected.contains(entry.hash)) {
                entry.action = action;
            }
        }
        return plan;
    }
    QList<RebaseEntry> result;
    QList<RebaseEntry> joined;
    qsizetype target = -1;
    for (const RebaseEntry& entry : plan) {
        if (!selected.contains(entry.hash)) {
            result.append(entry);
        } else if (target < 0) {
            result.append(entry);
            target = result.size();
        } else {
            joined.append(entry);
            joined.last().action = RebaseAction::Squash;
        }
    }
    if (target >= 0) {
        for (qsizetype i = 0; i < joined.size(); ++i) {
            result.insert(target + i, joined[i]);
        }
    }
    return result;
}

RebaseScript buildRebaseScript(const QList<RebaseEntry>& plan) {
    RebaseScript script;
    QStringList lines;
    for (int row = 0; row < plan.size(); ++row) {
        const RebaseEntry& entry = plan[row];
        RebaseAction command = entry.action;
        if (command == RebaseAction::Reword) {
            command = RebaseAction::Pick;
        } else if (command == RebaseAction::Squash) {
            // 訊息由後面的 exec 一次給定，squash 本身不必開編輯器 / The exec below sets the message, so squash needs no editor.
            command = RebaseAction::Fixup;
        }
        lines.append(QStringLiteral("%1 %2 %3").arg(rebaseActionName(command), entry.hash, entry.subject));
        if (entry.action == RebaseAction::Drop || groupContinuesAfter(plan, row)) {
            continue;
        }
        const QString message = rebaseGroupMessage(plan, rebaseGroupHead(plan, row));
        if (!message.isEmpty()) {
            script.messages.append(message + u'\n');
            lines.append(amendLine(script.messages.size()));
        }
    }
    script.todo = lines.join(u'\n') + u'\n';
    return script;
}

QList<RebaseTodoLine> parseRebaseTodo(const QString& text) {
    QList<RebaseTodoLine> lines;
    for (const QString& raw : text.split(u'\n')) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) {
            continue;
        }
        lines.append({line.section(u' ', 0, 0), line.section(u' ', 1).trimmed()});
    }
    return lines;
}

RebaseOutcome runInteractiveRebase(const GitContext& context, const QString& upstream, const QList<RebaseEntry>& plan,
                                   bool autostash) {
    QDir folder(QDir(context.gitDir).filePath(QLatin1StringView(kRebaseFolder)));
    folder.removeRecursively();
    const RebaseScript script = buildRebaseScript(plan);
    bool written = QDir().mkpath(folder.path()) && writeText(folder.filePath(QLatin1StringView(kTodoFile)), script.todo);
    for (qsizetype i = 0; written && i < script.messages.size(); ++i) {
        written = writeText(folder.filePath(QStringLiteral("message-%1").arg(i + 1)), script.messages[i]);
    }
    if (!written) {
        return {false, false, false, {},
                QCoreApplication::translate("GitRebase", "Could not prepare the rebase in %1.").arg(folder.path())};
    }
    GitContext run = context;
    run.environment.insert(QStringLiteral("GIT_SEQUENCE_EDITOR"), QString::fromLatin1(kSequenceEditor));
    run.environment.insert(QString::fromLatin1(kTodoVariable),
                           QDir::fromNativeSeparators(folder.filePath(QLatin1StringView(kTodoFile))));
    run.environment.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
    run.environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    QStringList arguments{QStringLiteral("rebase"), QStringLiteral("--interactive")};
    if (autostash) {
        arguments.append(QStringLiteral("--autostash"));
    }
    // 上游一律是 readRebaseRange 解析過的提交編號，不會被當成選項 / The upstream is always a commit id resolved by
    // readRebaseRange, so it can never be read as an option.
    arguments.append(upstream.isEmpty() ? QStringLiteral("--root") : upstream);
    const auto result = runGitWorker(run, arguments);
    const QString output = (QString::fromUtf8(result.data) + u'\n' + result.error).trimmed();
    return readRebaseState(context, result.ok, output);
}

RebaseOutcome readRebaseState(const GitContext& context, bool ok, const QString& output) {
    RebaseOutcome outcome{ok, detectGitOperation(context.gitDir) == GitOperation::Rebase, false, {}, output};
    if (!outcome.stopped) {
        // 結束了（成功或沒開始）就收掉訊息檔；中止後留下的會在下一次變基開始時清掉
        // Once over (finished or never started) the message files go; any left by an abort are cleared at the next start.
        QDir(QDir(context.gitDir).filePath(QLatin1StringView(kRebaseFolder))).removeRecursively();
        return outcome;
    }
    const auto unmerged = runGitWorker(context, {QStringLiteral("diff"), QStringLiteral("--name-only"),
                                                 QStringLiteral("--diff-filter=U"), QStringLiteral("-z")});
    outcome.conflicts = unmerged.ok && !unmerged.data.isEmpty();
    QFile done(QDir(context.gitDir).filePath(QStringLiteral("rebase-merge/done")));
    if (done.open(QIODevice::ReadOnly)) {
        const QList<RebaseTodoLine> lines = parseRebaseTodo(QString::fromUtf8(done.readAll()));
        if (!lines.isEmpty()) {
            outcome.stoppedAt = (lines.last().command + u' ' + lines.last().argument).trimmed();
        }
    }
    return outcome;
}

}  // namespace je
