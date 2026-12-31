#pragma once

#include "core/GitRepository.h"
#include "core/MergeRequests.h"
#include "core/PullRequestFeedback.h"
#include "core/PullRequests.h"
#include "core/ReviewComments.h"

#include <QByteArray>
#include <QList>
#include <QPointer>
#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QProcess;
class QTabWidget;
class QTextBrowser;
class QTimer;
class QToolButton;
class QTreeWidget;

namespace je {

class PullRequestChecksView;
class PullRequestThreadsView;

/// PyCharm 的「Pull Requests」與「Merge Requests」工具視窗：清單、篩選、詳細資料（說明、檢查、留言、變更的檔案）、
/// 在瀏覽器開啟、簽出與建立。依遠端用使用者已登入的 gh（GitHub）或 glab（GitLab）CLI；編輯器不碰權杖。
/// PyCharm's "Pull Requests" and "Merge Requests" tool windows: the list, filters, details (description, checks,
/// comments, changed files), Open in Browser, Checkout and Create. The remote decides between the user's signed-in gh
/// (GitHub) and glab (GitLab) CLI; the editor never handles a token.
class PullRequestsPanel final : public QWidget {
    Q_OBJECT

public:
    /// command 空白時在 PATH 找 gh 或 glab（略過專案內的同名程式）；測試可給替身程式與前置參數。
    /// An empty command finds gh or glab on PATH, skipping same-named programs inside the project. Tests may pass a
    /// stand-in program with leading arguments.
    PullRequestsPanel(GitRepository* repository, GitRepository::SaveAll saveAll, QStringList command = {},
                      QWidget* parent = nullptr);
    ~PullRequestsPanel() override;

    void refresh();
    /// 從目前的分支建立 Pull Request（Git › Create Pull Request…）/ Create a pull request from the current branch.
    void createPullRequest();

signals:
    void message(const QString& text);
    /// 失敗的紀錄或別人的意見要交給代理 / A failure's log or other people's comments are to go to an agent.
    void sendRequested(const QString& text);
    /// 這些意見要出現在審查視窗的那幾行 / These comments are to appear at their lines in the review window.
    void reviewRequested(const QList<je::ReviewComment>& comments);

protected:
    void showEvent(QShowEvent* event) override;

private:
    using Done = std::function<void(bool ok, const QByteArray& output, const QString& error)>;
    /// 每種請求一個位置；新的請求取代同位置還在跑的舊請求 / One slot per kind of request; a new request replaces
    /// the one still running in its slot.
    enum class Slot { List, Details, Comments, Checks, Threads, Log, Files, Diff, Action, Count };
    struct Client {
        Forge forge = Forge::GitHub;
        QString program;
    };
    struct CreateContext;

    QWidget* createToolBar();
    QWidget* createDetails();
    void run(Slot slot, const QStringList& arguments, qsizetype limit, int timeoutMs, Done done, const QByteArray& input = {});
    void withProgram(std::function<void()> next);
    void projectChanged();
    void cancelAll();
    void useClient(const Client& client);
    void useForge(Forge forge);
    /// 遠端看不出是哪一家時，前一個 CLI 不認得就換下一個；沒有下一個時為假
    /// When the remote does not tell the forge, a CLI that does not know it gives way to the next; false with none left.
    bool tryNextClient();
    void clientsFound(std::optional<Forge> forge, const QList<Client>& clients);
    QString pick(const QString& github, const QString& gitlab) const { return forge_ == Forge::GitLab ? gitlab : github; }
    /// GitHub 寫 #12，GitLab 寫 !12 / GitHub writes #12 and GitLab !12.
    QString numberText(int number) const;
    void showStatus(const QString& text);
    void showFailure(const QString& error);
    void checkSignIn();
    void loadList();
    void showList(const QList<PullRequest>& requests);
    void applyFilter();
    void updateButtons();
    void selectionChanged();
    void clearDetails();
    void showDetailsFailure(const QString& error);
    void loadMergeRequest(int number);
    void loadMergeRequestParts(int number, const PipelineRef& pipeline);
    void showDetails(const PullRequestDetails& details);
    void showMeta();
    void showChecks(const QList<PullRequestCheck>& checks);
    void showComments(const QList<PullRequestComment>& comments);
    void loadLog(const PullRequestCheck& check);
    void loadThreads();
    void loadThreadPage(const QList<ReviewThread>& earlier, int page, const QString& cursor);
    void showThreads(const QList<ReviewThread>& threads);
    void placeThreads();
    void review(const QList<ReviewThread>& threads);
    void loadFiles(int number);
    void loadFilesFromDiff(int number);
    void showFiles(const QStringList& files);
    void fetchDiff(int number, std::function<void(const QString&)> next);
    void showFileDiff(const QString& path, const QString& diff);
    void openInBrowser();
    void checkout(int number);
    void startCheckout(int number);
    void askPullRequest(const CreateContext& context);
    void submitPullRequest(const PullRequestDraft& draft, const QString& body, const QStringList& push);
    int selectedNumber() const;

    GitRepository* repository_;
    GitRepository::SaveAll saveAll_;
    QStringList command_;
    bool fixedCommand_;
    QStringList program_;
    Forge forge_ = Forge::GitHub;
    QList<Client> others_;
    bool ready_ = false;
    QString root_;
    bool resolving_ = false;
    bool signedIn_ = false;
    bool stale_ = true;
    std::function<void()> pending_;
    std::array<QPointer<QProcess>, static_cast<std::size_t>(Slot::Count)> running_;
    QList<PullRequest> requests_;
    PullRequestDetails shown_;
    int diffNumber_ = 0;
    QString diffText_;

    QComboBox* state_ = nullptr;
    QComboBox* scope_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QToolButton* browse_ = nullptr;
    QToolButton* checkout_ = nullptr;
    QToolButton* create_ = nullptr;
    QLabel* status_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* meta_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QTextBrowser* description_ = nullptr;
    QTextBrowser* comments_ = nullptr;
    PullRequestChecksView* checks_ = nullptr;
    PullRequestThreadsView* threads_ = nullptr;
    QTreeWidget* files_ = nullptr;
    QTimer* selectTimer_ = nullptr;
};

}  // namespace je
