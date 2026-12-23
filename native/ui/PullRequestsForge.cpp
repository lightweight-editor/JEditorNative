// PullRequestsPanel 判斷遠端是 GitHub 還是 GitLab、找到對應的 CLI 並確認登入。
// PullRequestsPanel telling whether the remote is GitHub or GitLab, finding the matching CLI and checking the sign-in.

#include "ui/PullRequestsPanel.h"

#include "core/GitWorker.h"
#include "core/RemoteJobs.h"

#include <QProcessEnvironment>
#include <QToolButton>
#include <QTreeWidget>

#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kSignInTimeoutMs = 60000;
constexpr qsizetype kMaxErrorChars = 300;

}  // namespace

QString PullRequestsPanel::numberText(int number) const {
    return (forge_ == Forge::GitLab ? u'!' : u'#') + QString::number(number);
}

// 在工作執行緒上讀遠端並找 CLI：逐一檢查 PATH 的資料夾，略過專案內的同名程式
// The remotes are read and the CLI found on a worker thread: every PATH folder is checked and a same-named program inside
// the project is skipped.
void PullRequestsPanel::withProgram(std::function<void()> next) {
    if (ready_) {
        next();
        return;
    }
    pending_ = std::move(next);
    if (resolving_ || !repository_->isValid()) {
        return;
    }
    resolving_ = true;
    struct Found {
        std::optional<Forge> forge;
        QList<Client> clients;
    };
    auto found = std::make_shared<Found>();
    repository_->runTask(GitRepository::Lane::Read, this, [found, fixed = fixedCommand_, root = root_](const GitContext& git) {
        found->forge = forgeOfRemotes(runGitWorker(git, {QStringLiteral("remote"), QStringLiteral("-v")}).data);
        const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        for (const Forge forge : {Forge::GitHub, Forge::GitLab}) {
            if (fixed || (found->forge && *found->forge != forge)) {
                continue;
            }
            const QString program = trustedClient(forge == Forge::GitLab ? QStringLiteral("glab") : QStringLiteral("gh"), environment, root);
            if (!program.isEmpty()) {
                found->clients.append({forge, program});
            }
        }
    }, [this, found, root = root_] {
        if (root == root_) {
            clientsFound(found->forge, found->clients);
        }
    });
}

void PullRequestsPanel::clientsFound(std::optional<Forge> forge, const QList<Client>& clients) {
    resolving_ = false;
    useForge(forge.value_or(Forge::GitHub));
    if (!fixedCommand_) {
        if (clients.isEmpty()) {
            pending_ = {};
            showStatus(!forge ? tr("Neither the GitHub CLI (gh) nor the GitLab CLI (glab) was found on PATH. Install one and sign in.")
                              : pick(tr("The GitHub CLI (gh) was not found on PATH. Install it and run gh auth login."),
                                     tr("The GitLab CLI (glab) was not found on PATH. Install it and run glab auth login.")));
            return;
        }
        others_ = clients.mid(1);
        useClient(clients.first());
    }
    ready_ = true;
    if (auto next = std::exchange(pending_, {})) {
        next();
    }
}

void PullRequestsPanel::useClient(const Client& client) {
    program_ = {client.program};
    signedIn_ = false;
    useForge(client.forge);
}

void PullRequestsPanel::useForge(Forge forge) {
    forge_ = forge;
    list_->headerItem()->setText(0, pick(tr("Pull Request"), tr("Merge Request")));
    const QString create = pick(tr("Create Pull Request…"), tr("Create Merge Request…"));
    create_->setText(create);
    create_->setToolTip(create);
}

bool PullRequestsPanel::tryNextClient() {
    if (others_.isEmpty()) {
        return false;
    }
    useClient(others_.takeFirst());
    refresh();
    return true;
}

// glab 的登入狀態是分主機的，直接列出就知道 / glab signs in per host, so listing tells whether it is signed in.
void PullRequestsPanel::checkSignIn() {
    if (forge_ == Forge::GitLab) {
        signedIn_ = true;
        loadList();
        return;
    }
    showStatus(tr("Checking the GitHub CLI sign-in…"));
    run(Slot::List, ghAuthStatusArguments(), kMaxPullRequestOutput, kSignInTimeoutMs, [this](bool ok, const QByteArray&, const QString&) {
        if (!ok) {
            if (!tryNextClient()) {
                showStatus(tr("The GitHub CLI is not signed in. Run gh auth login in a terminal, then refresh."));
            }
            return;
        }
        signedIn_ = true;
        loadList();
    });
}

void PullRequestsPanel::showFailure(const QString& error) {
    const GhFailure failure = forge_ == Forge::GitLab ? classifyGlabFailure(error) : classifyGhFailure(error);
    if (failure != GhFailure::Other && tryNextClient()) {
        return;
    }
    switch (failure) {
    case GhFailure::NotSignedIn:
        signedIn_ = false;
        showStatus(pick(tr("The GitHub CLI is not signed in. Run gh auth login in a terminal, then refresh."),
                        tr("The GitLab CLI is not signed in. Run glab auth login in a terminal, then refresh.")));
        return;
    case GhFailure::NoGitHubRemote:
        showStatus(pick(tr("This repository has no GitHub remote."),
                        tr("No remote of this repository is on a GitLab server that glab knows. Run glab auth login for that server.")));
        return;
    case GhFailure::Other: break;
    }
    const QString reason = error.trimmed().section(u'\n', 0, 0).trimmed().left(kMaxErrorChars);
    showStatus(pick(tr("Pull requests could not be listed: %1"), tr("Merge requests could not be listed: %1")).arg(reason));
}

}  // namespace je
