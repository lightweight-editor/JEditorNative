#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

class QLockFile;

namespace je {

/// 命令列要求的事：開什麼、停在哪一行、要不要直接開審查視窗。
/// What the command line asks for: what to open, at which line, and whether to go straight to the review window.
struct LaunchRequest {
    /// 絕對路徑；空的表示還原上次的工作階段 / Absolute; empty restores the last session.
    QString path;
    int line = 0;  ///< 從 1 開始，0 表示沒指定 / From 1; 0 when not given.
    bool review = false;
    /// 啟動後只留在系統匣，給需要編輯器的 AI 用戶端 / Start in the tray only, for an AI client that needs the editor.
    bool background = false;
    /// AI 用戶端的輔助程式在等編輯器連上這個管道；不必把視窗帶到前面
    /// The helper of an AI client waits for the editor on this pipe. The window need not come to the front.
    QString mcpPipe = {};
    /// 另一個編輯器視窗的使用者要到這個終端機裡的代理那裡 / The user of another editor window wants to go to the agent in this terminal.
    QString terminal = {};
    /// 指定回合時不能跳到同一個終端機之後的回合 / A request for a particular turn must not open a later one in the same terminal.
    QString turn = {};

    bool operator==(const LaunchRequest&) const = default;
};

/// `[--review | --background] [資料夾 | 檔案[:行[:欄]]]`，arguments 不含程式名稱 / arguments excludes the program name.
LaunchRequest parseLaunchArguments(const QStringList& arguments, const QString& currentFolder);

/// 只有本程式產生的管道名稱才算數 / Only pipe names made by this program count.
bool isMcpPipeName(const QString& name);
QString newMcpPipeName();

QByteArray serializeLaunchRequest(const LaunchRequest& request);
/// 內容不完整或路徑不是絕對路徑時回傳空值 / Nothing when it is incomplete or its path is not absolute.
std::optional<LaunchRequest> readLaunchRequest(const QByteArray& json);

/// path 就是 root 或在它底下；只比較文字 / path is root or below it. Compares the text only.
bool isWithin(const QString& path, const QString& root);
/// path 在這個專案裡，而且不在它底下的另一個工作樹裡（那是另一份程式碼）。會讀磁碟。
/// path is in this project and not in another worktree below it, which would be a different copy of the code. Reads the disk.
bool belongsToProject(const QString& path, const QString& root);

/// 登記「這個專案開在這個視窗」，並接收之後從命令列來的要求。用設定資料夾裡的檔案傳遞，編輯器不必載入 QtNetwork。
/// Registers that a project is open in this window and receives later requests from the command line. They travel as files in
/// the settings folder, so the editor needs no QtNetwork.
class ProjectInstance final : public QObject {
    Q_OBJECT

public:
    static constexpr int kHandOverMs = 2000;

    ProjectInstance(QString parentFolder, QFileSystemWatcher* watcher, QObject* parent = nullptr);
    ~ProjectInstance() override;

    /// 空的表示專案關掉了；已有別的視窗登記同一個專案時不搶 / Empty when the project was closed. A project that another window
    /// registered already is left to it.
    void claim(const QString& projectRoot);
    bool isClaimed() const { return lock_ != nullptr; }

    /// 只看仍在執行的視窗登記，不傳要求，也不取得視窗的鎖。
    /// Read live project registrations without sending requests or taking a window's lock.
    static QStringList openProjects(const QString& parentFolder);

    /// 交給已經開著這個專案的視窗；它接手了才回傳 true / Give the request to the window that has the project open; true once it
    /// has taken it.
    static bool handOver(const QString& parentFolder, const LaunchRequest& request, int timeoutMs = kHandOverMs);

signals:
    void requested(const je::LaunchRequest& request);

private:
    void release();
    void readRequests(bool retry = true);

    QString parentFolder_;
    /// 視窗關閉時可能比這個物件先消失 / May be gone before this object when the window closes.
    QPointer<QFileSystemWatcher> watcher_;
    QString folder_;
    QString root_;
    QString prefix_;
    std::unique_ptr<QLockFile> lock_;
};

}  // namespace je
