#pragma once

#include "core/AgentLimits.h"
#include "core/ProcessTree.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class QProcess;
class QTimer;

namespace je {

/// 隨時知道每個代理的方案還剩多少。Claude Code 與 Codex 自己把它記在這台電腦上，讀檔就好，不碰登入資料。
/// Antigravity 沒有記，要執行它自己的 `agy usage` 去問，會用到網路與使用者的帳號，所以使用者答應了才問。
/// Knows how much of each agent's plan is left. Claude Code and Codex note it on this computer, so files are read and no sign-in is
/// touched. Antigravity does not: its own `agy usage` has to be asked, which uses the network and the user's account, so it is asked
/// only once the user agreed.
class AgentLimitWatch final : public QObject {
    Q_OBJECT

public:
    /// 讀一次約幾十毫秒 / One reading takes some tens of milliseconds.
    static constexpr int kReadMs = 60 * 1000;
    static constexpr int kSoonMs = 5 * 1000;
    static constexpr int kAskMs = 10 * 60 * 1000;

    explicit AgentLimitWatch(QString configFolder, QObject* parent = nullptr);
    ~AgentLimitWatch() override;

    void refresh();
    void manualRefresh();
    /// 代理的狀態可能一直變，合併成一次 / An agent's state may change all the time, so this gathers the calls into one reading.
    void refreshSoon();
    const QList<AgentQuota>& quotas() const { return quotas_; }
    bool usesClaude() const { return usesClaude_; }
    /// Claude Code 會在每次回答後把額度交給編輯器 / Claude Code passes its limits on to the editor after each answer.
    bool isClaudeConnected() const { return isClaudeConnected_; }

    /// 這台電腦上有 Antigravity CLI / The Antigravity CLI is on this computer.
    bool hasAntigravity() const { return !antigravity_.isEmpty(); }
    bool asksAntigravity() const;
    void setAsksAntigravity(bool asks);
    /// 問不到的原因，沒問題時是空的 / Why it could not be asked, or empty.
    QString antigravityProblem() const { return problem_; }
    /// 測試用假的程式代替 / Tests put a stand-in here.
    void setAntigravity(const QStringList& command);

signals:
    void changed();

private:
    struct Reading {
        QList<AgentLimit> limits;
        bool usesClaude = false;
        bool isClaudeConnected = false;
        QString antigravity;
    };
    using Answer = std::function<void(bool succeeded, const QByteArray& output)>;

    void take(const Reading& reading);
    void askWhenDue(const QList<AgentLimit>& known);
    void ask();
    void run(const QStringList& arguments, Answer answer);
    void fail(const QString& problem);

    QString configFolder_;
    /// 只有工作執行緒會用 / Used by the worker only.
    std::shared_ptr<AgentLimitReader> reader_;
    QList<AgentQuota> quotas_;
    bool usesClaude_ = false;
    bool isClaudeConnected_ = false;
    bool reading_ = false;
    bool again_ = false;
    bool forceRead_ = false;
    QTimer* timer_;
    QTimer* soon_;
    QStringList antigravity_;
    /// 版本夠新，`usage` 是免費的子指令 / New enough for `usage` to be a command of its own, which costs nothing.
    bool isNewEnough_ = false;
    QString problem_;
    QElapsedTimer sinceAsked_;
    QProcess* process_ = nullptr;
    std::unique_ptr<ProcessTree> tree_;
};

}  // namespace je
