#include "ui/GitRebaseFlow.h"

#include "core/Settings.h"
#include "ui/InteractiveRebaseDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>

#include <algorithm>
#include <memory>

namespace je {

namespace {

// PyCharm 記得上次是否勾選互動 / PyCharm remembers whether Interactive was ticked last time.
constexpr char kInteractiveKey[] = "git/rebaseInteractive";
constexpr int kShortHashLength = 8;

// 「pick <完整編號> 標題」換成「<短編號> 標題」/ Turn "pick <full id> subject" into "<short id> subject".
QString describeStop(const QString& line) {
    const QString command = line.section(u' ', 0, 0);
    if (command == QStringLiteral("exec") || line.isEmpty()) {
        return line;
    }
    return (line.section(u' ', 1, 1).left(kShortHashLength) + u' ' + line.section(u' ', 2)).trimmed();
}

// 在讀取通道上列出分支，略過目前的分支與 origin/HEAD 這類別名；使用者已經輸入的文字保留
// List the branches on the read lane, leaving out the current one and aliases such as origin/HEAD; text the user
// already typed stays.
void fillBranches(GitRepository* repository, QComboBox* onto) {
    const QString current = repository->status().branch;
    repository->run({QStringLiteral("branch"), QStringLiteral("-a"), QStringLiteral("--format=%(refname:short)")},
                    GitRepository::Lane::Read, onto, [onto, current](bool ok, const QByteArray& output, const QString&) {
        const QString typed = onto->currentText();
        for (const QString& line : ok ? QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts) : QStringList()) {
            const QString name = line.trimmed();
            if (!name.isEmpty() && name != current && !name.endsWith(QStringLiteral("/HEAD"))) {
                onto->addItem(name);
            }
        }
        onto->setEditText(typed);
    });
}

}  // namespace

GitRebaseFlow::GitRebaseFlow(QWidget* window, GitRepository* repository, SaveAll saveAll)
    : QObject(repository), window_(window), repository_(repository), saveAll_(std::move(saveAll)) {
    setObjectName(QStringLiteral("gitRebaseFlow"));
}

GitRebaseFlow* GitRebaseFlow::find(GitRepository* repository) {
    return repository != nullptr ? repository->findChild<GitRebaseFlow*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}

bool GitRebaseFlow::requireIdle() {
    if (!repository_->isValid()) {
        emit message(tr("The project is not in a Git repository"));
        return false;
    }
    if (repository_->operation() != GitOperation::None) {
        emit message(tr("Finish or abort the operation in progress first"));
        return false;
    }
    return true;
}

void GitRebaseFlow::showRebaseDialog(const QString& upstream) {
    if (!requireIdle()) {
        return;
    }
    // 用 open() 而不是 exec()：分支清單在背景讀，倉庫也可能在等待時換掉
    // open() rather than exec(): the branches are read in the background, and the repository may change meanwhile.
    auto* dialog = new QDialog(window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("rebaseDialog");
    dialog->setWindowTitle(tr("Rebase"));
    auto* onto = new QComboBox(dialog);
    onto->setObjectName("rebaseOnto");
    onto->setEditable(true);
    onto->setEditText(upstream.isEmpty() ? repository_->status().upstream : upstream);
    auto* interactive = new QCheckBox(tr("Interactive"), dialog);
    interactive->setChecked(openSettings()->value(QLatin1StringView(kInteractiveKey), false).toBool());
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Rebase"));
    auto* form = new QFormLayout(dialog);
    form->addRow(tr("Onto branch or commit:"), onto);
    form->addRow(interactive);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
    fillBranches(repository_, onto);
    connect(dialog, &QDialog::accepted, this, [this, onto, interactive] {
        openSettings()->setValue(QLatin1StringView(kInteractiveKey), interactive->isChecked());
        Request request;
        request.upstream = onto->currentText().trimmed();
        request.interactive = interactive->isChecked();
        if (!request.upstream.isEmpty() && requireIdle()) {
            load(request);
        }
    });
    dialog->open();
}

void GitRebaseFlow::rebaseCommits(const QStringList& hashes, RebaseAction preset) {
    if (hashes.isEmpty() || !requireIdle()) {
        return;
    }
    if (preset == RebaseAction::Squash && hashes.size() < 2) {
        emit message(tr("Select at least two commits to squash"));
        return;
    }
    Request request;
    request.fromCommit = true;
    request.selected = hashes;
    request.preset = preset;
    // 清單是新的在前，最後一個選取的是最舊的；從它開始變基 / The list is newest first, so the last selected commit is
    // the oldest one, where the rebase starts.
    request.upstream = hashes.last();
    load(request);
}

void GitRebaseFlow::rewordCommit(const QString& hash) {
    rebaseCommits({hash}, RebaseAction::Reword);
}

void GitRebaseFlow::load(const Request& pending) {
    // 先存檔：變基會改寫磁碟上的檔案 / Save first: the rebase rewrites files on disk.
    if (!repository_->prepareWrite(this, saveAll_, [this, pending] { load(pending); })) {
        return;
    }
    Request request = pending;
    request.expected = repository_->checkpoint();
    auto range = std::make_shared<RebaseRange>();
    repository_->runTask(GitRepository::Lane::Read, this, [request, range](const GitContext& ctx) {
        QString upstream = request.upstream;
        if (request.fromCommit) {
            upstream = upstreamOfCommit(ctx, request.upstream, &range->error);
            if (!range->error.isEmpty()) {
                return;
            }
        }
        *range = readRebaseRange(ctx, upstream);
    }, [this, request, range] {
        if (request.expected == repository_->checkpoint()) {
            loaded(request, *range);
        } else {
            emit message(tr("The repository changed while the rebase was being prepared; start it again."));
        }
    });
}

void GitRebaseFlow::loaded(const Request& request, const RebaseRange& range) {
    if (!range.error.isEmpty()) {
        QMessageBox::warning(window_, tr("Rebase"), range.error);
        return;
    }
    const bool contained = std::all_of(request.selected.cbegin(), request.selected.cend(), [&range](const QString& hash) {
        return std::any_of(range.entries.cbegin(), range.entries.cend(),
                           [&hash](const RebaseEntry& entry) { return entry.hash.startsWith(hash) || hash.startsWith(entry.hash); });
    });
    if (!contained) {
        QMessageBox::warning(window_, tr("Rebase"), tr("Select commits of the current branch that are not merge commits."));
        return;
    }
    if (request.interactive && range.entries.isEmpty()) {
        emit message(tr("There are no commits to rebase"));
        return;
    }
    bool autostash = false;
    if (!confirm(request, range, &autostash)) {
        return;
    }
    if (request.preset == RebaseAction::Drop) {
        const auto count = static_cast<int>(request.selected.size());
        if (QMessageBox::question(window_, tr("Drop Commits"), tr("Drop %n commit(s) from the current branch?", nullptr, count)) ==
            QMessageBox::Yes) {
            const QSet<QString> selected(request.selected.cbegin(), request.selected.cend());
            start(request, range, presetRebasePlan(range.entries, selected, RebaseAction::Drop), autostash);
        }
    } else if (request.preset == RebaseAction::Reword) {
        askMessageAndStart(request, range, autostash);
    } else if (!request.interactive) {
        start(request, range, {}, autostash);
    } else {
        openDialog(request, range, autostash);
    }
}

bool GitRebaseFlow::confirm(const Request& request, const RebaseRange& range, bool* autostash) {
    if (request.interactive && range.hasMerges) {
        QMessageBox::warning(window_, tr("Rebase"),
                             tr("The commits to rebase include merge commits. Rebasing merges is not supported here; "
                                "use git rebase --rebase-merges in a terminal instead."));
        return false;
    }
    // 互動式視窗自己會標示已推送的提交，其餘情況先問一聲
    // The interactive window marks pushed commits itself; otherwise ask first.
    const bool dialog = request.interactive && (request.preset == RebaseAction::Pick || request.preset == RebaseAction::Squash);
    const bool pushed = std::any_of(range.entries.cbegin(), range.entries.cend(), [](const RebaseEntry& entry) { return entry.pushed; });
    if (pushed && !dialog &&
        QMessageBox::question(window_, tr("Rebase"),
                              tr("Some of these commits were already pushed. Rewriting them changes history that others "
                                 "may have, and pushing afterwards needs --force. Continue?")) != QMessageBox::Yes) {
        return false;
    }
    if (range.dirty) {
        // 和 PyCharm 一樣先收起未提交的修改，變基結束後放回 / As in PyCharm, uncommitted changes are put aside and
        // restored when the rebase ends.
        if (QMessageBox::question(window_, tr("Rebase"),
                                  tr("There are uncommitted changes. Stash them during the rebase and restore them "
                                     "afterwards?")) != QMessageBox::Yes) {
            return false;
        }
        *autostash = true;
    }
    return true;
}

void GitRebaseFlow::askMessageAndStart(const Request& request, const RebaseRange& range, bool autostash) {
    QList<RebaseEntry> plan = range.entries;
    const auto target = std::find_if(plan.begin(), plan.end(), [&request](const RebaseEntry& entry) {
        return entry.hash.startsWith(request.selected.first()) || request.selected.first().startsWith(entry.hash);
    });
    if (target == plan.end()) {
        return;
    }
    bool accepted = false;
    const QString text = QInputDialog::getMultiLineText(window_, tr("Edit Commit Message"),
                                                        tr("New message for %1:").arg(target->shortHash), target->message,
                                                        &accepted).trimmed();
    if (!accepted || text.isEmpty() || text == target->message.trimmed()) {
        return;
    }
    target->action = RebaseAction::Reword;
    target->newMessage = text;
    start(request, range, plan, autostash);
}

void GitRebaseFlow::openDialog(const Request& request, const RebaseRange& range, bool autostash) {
    const QSet<QString> selected(request.selected.cbegin(), request.selected.cend());
    const QList<RebaseEntry> plan = request.preset == RebaseAction::Squash
                                        ? presetRebasePlan(range.entries, selected, RebaseAction::Squash)
                                        : range.entries;
    auto* dialog = new InteractiveRebaseDialog(window_, range.entries, plan);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
    connect(dialog, &InteractiveRebaseDialog::startRequested, this,
            [this, request, range, autostash](const QList<RebaseEntry>& chosen) { start(request, range, chosen, autostash); });
    if (request.preset == RebaseAction::Squash) {
        // 顯示合併後的訊息，讓使用者直接修改 / Show the combined message so the user can edit it right away.
        dialog->selectCommit(request.selected.last());
    }
    dialog->open();
}

void GitRebaseFlow::start(const Request& request, const RebaseRange& range, const QList<RebaseEntry>& plan,
                          bool autostash) {
    if (request.expected != repository_->checkpoint() || repository_->operation() != GitOperation::None) {
        emit message(tr("The repository changed while the rebase was being prepared; start it again."));
        return;
    }
    emit message(tr("Rebasing…"));
    emit repository_->log(QStringLiteral("$ git rebase %1%2%3")
                              .arg(request.interactive ? QStringLiteral("--interactive ") : QString(),
                                   autostash ? QStringLiteral("--autostash ") : QString(),
                                   range.upstream.isEmpty() ? QStringLiteral("--root") : range.upstream));
    auto outcome = std::make_shared<RebaseOutcome>();
    const bool interactive = request.interactive;
    repository_->runTask(GitRepository::Lane::Write, this, [outcome, range, plan, interactive, autostash](const GitContext& ctx) {
        if (interactive) {
            *outcome = runInteractiveRebase(ctx, range.upstream, plan, autostash);
            return;
        }
        QStringList arguments{QStringLiteral("rebase")};
        if (autostash) {
            arguments.append(QStringLiteral("--autostash"));
        }
        arguments.append(range.upstream);
        const auto result = runGitWorker(ctx, arguments);
        *outcome = readRebaseState(ctx, result.ok, (QString::fromUtf8(result.data) + u'\n' + result.error).trimmed());
    }, [this, outcome] { finish(*outcome); });
}

void GitRebaseFlow::finish(const RebaseOutcome& outcome) {
    if (!outcome.output.isEmpty()) {
        emit repository_->log(outcome.output);
    }
    // commandFinished 讓編輯器重新讀取被改寫的檔案；HEAD 變了 Git Log 也會跟著重新讀
    // commandFinished makes editors reload rewritten files; the changed HEAD reloads the Git Log too.
    emit repository_->commandFinished(outcome.ok || outcome.stopped, tr("Rebase"), outcome.output);
    repository_->scheduleRefresh();
    if (!outcome.stopped) {
        return;
    }
    const QString where = describeStop(outcome.stoppedAt);
    emit message(outcome.conflicts
                     ? tr("Rebase stopped at %1 because of conflicts. Resolve them, then use Continue, Skip or Abort in "
                          "the Commit tool window.").arg(where)
                     : tr("Rebase stopped at %1. Amend the commit if needed, then use Continue in the Commit tool "
                          "window.").arg(where));
    emit stopped(outcome.conflicts);
}

}  // namespace je
