#pragma once

#include "core/AgentLaunch.h"

#include <QDialog>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;

namespace je {

/// 選代理、寫下要做的事的欄位；新增工作樹與啟動代理共用 / The fields to choose an agent and say what to do, for a new worktree and for
/// starting an agent.
class AgentLaunchForm final : public QWidget {
    Q_OBJECT

public:
    /// 只有新的工作樹需要準備指令，也才可以不選代理 / Only a new worktree has a setup, and only there is the agent optional.
    enum class Purpose { NewWorktree, ExistingWorktree };

    /// 準備指令依主要工作樹分開記，只存在這台電腦的設定裡 / The setup is kept per main worktree, in this computer's settings only.
    AgentLaunchForm(Purpose purpose, QString mainPath, QWidget* parent = nullptr);

    AgentRequest value() const;
    void setPrompt(const QString& prompt);
    bool isValid() const;
    /// 下次打開時先填好 / Fills the form in the next time.
    void remember() const;

signals:
    void changed();

private:
    void chooseAgent();

    Purpose purpose_;
    QString mainPath_;
    QComboBox* agent_;
    QLineEdit* command_;
    QPlainTextEdit* prompt_;
    QPlainTextEdit* setup_;
};

/// 在既有的工作樹啟動代理 / Start an agent in a worktree that exists.
class StartAgentDialog final : public QDialog {
    Q_OBJECT

public:
    /// prompt 是先填好的要做的事 / prompt fills in the task beforehand.
    StartAgentDialog(const QString& folder, const QString& mainPath, const QString& prompt, QWidget* parent);
    AgentRequest value() const { return form_->value(); }

private:
    AgentLaunchForm* form_;
};

}  // namespace je
