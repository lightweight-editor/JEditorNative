#pragma once

#include "core/GitParse.h"

#include <QFrame>
#include <QList>
#include <QPointer>
#include <QString>
#include <QToolButton>

#include <functional>

class QLineEdit;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class GitIntegration;

/// 圓角方塊加專案名稱的縮寫；顏色由名稱決定，所以同一個專案每次都一樣。沒有可用的字元時是程式的圖示。
/// A rounded square with the initials of a project name. The colour comes from the name, so a project always looks the
/// same; a name without usable characters gets the program's icon.
QIcon projectBadge(const QString& name, int side, qreal ratio);

/// PyCharm New UI 主工具列左邊的專案小工具：彩色縮寫徽章加粗體專案名稱，按下去是專案選單
/// （新專案、開啟、複製倉庫、最近的專案、關閉專案）。
/// The project widget on the left of PyCharm's New UI main toolbar: a coloured initials badge and the
/// project name in bold; clicking it opens the project menu (new, open, clone, recent projects, close).
class ProjectWidget : public QToolButton {
    Q_OBJECT

public:
    /// 主視窗提供的動作 / What the main window provides.
    struct Hooks {
        std::function<QString()> projectRoot;
        std::function<void()> newProject;
        std::function<void()> open;
        /// 沒有時不列出 Clone Repository… / Clone Repository… is left out when unset.
        std::function<void()> cloneRepository;
        std::function<void(const QString& root)> openRecent;
        std::function<void()> closeProject;
    };

    ProjectWidget(Hooks hooks, QWidget* parent);

    /// 依目前的專案重畫名稱與徽章 / Redraw the name and badge for the current project.
    void refresh();

protected:
    void changeEvent(QEvent* event) override;

private:
    void populateMenu();
    void addRecentProjects();
    QString currentRoot() const;

    Hooks hooks_;
    QMenu* menu_;
};

/// 分支彈出選單：搜尋欄、常用 Git 動作，再來是本地與遠端分支；每個分支有自己的子選單。
/// The branch popup: a search field, the everyday Git actions, then the local and remote branches,
/// each with its own submenu.
class BranchPopup : public QFrame {
    Q_OBJECT

public:
    BranchPopup(GitIntegration* git, QList<GitBranch> branches, QWidget* parent);

    /// 在 anchor 下方顯示並聚焦搜尋欄 / Show below anchor with the search field focused.
    void showBelow(QWidget* anchor);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Entry {
        QString text;
        std::function<void()> run;
    };

    void rebuild();
    void addBranchGroup(const QString& title, const QList<GitBranch>& branches);
    void step(int direction);
    void activate(QTreeWidgetItem* item);
    void showBranchMenu(QTreeWidgetItem* item);
    void runAndClose(std::function<void()> job);
    bool isBranch(const QTreeWidgetItem* item) const;

    GitIntegration* git_;
    QList<GitBranch> branches_;
    /// 目前樹裡的分支，項目以索引指到這裡 / The branches now in the tree; items point here by index.
    QList<GitBranch> shown_;
    QList<Entry> actions_;
    QLineEdit* search_;
    QTreeWidget* tree_;
};

/// 主工具列的 VCS 小工具：分支圖示、目前分支與進出提交數；按下去開分支彈出選單。
/// 不是 Git 倉庫時顯示「Version Control」，按下去提供複製倉庫與版本控制設定。
/// The main toolbar's VCS widget: a branch icon, the current branch and the incoming and outgoing
/// commit counts; clicking it opens the branch popup. Outside a Git repository it reads "Version
/// Control" and offers cloning and the version control settings.
class VcsWidget : public QToolButton {
    Q_OBJECT

public:
    struct Hooks {
        std::function<void()> cloneRepository;
        std::function<void()> versionControlSettings;
    };

    VcsWidget(GitIntegration* git, Hooks hooks, const QIcon& icon, QWidget* parent);

    /// 依倉庫狀態更新文字（狀態本來就會在存檔、切回視窗與 git 命令後重讀，這裡不另外輪詢）。
    /// Update the text from the repository status, which is already re-read after saves, window
    /// activation and git commands; nothing extra is polled here.
    void refresh();
    void showPopup();

protected:
    void changeEvent(QEvent* event) override;

private:
    void showSetupMenu();

    GitIntegration* git_;
    Hooks hooks_;
    QPointer<BranchPopup> popup_;
};

}  // namespace je
