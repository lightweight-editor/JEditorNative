#pragma once

#include <QObject>
#include <QString>

#include <functional>

class QMenu;
class QWidget;

namespace je {

class CodeEditor;
class GitRepository;

/// 較少用但 PyCharm 與原版 JEditor 都有的 Git 功能：blame 註記、檔案歷史、stash、複製遠端倉庫、
/// 在變更之間跳、還原游標所在的變更，以及並排差異。全部都是背景執行的 git 命令。
/// The less frequent Git features PyCharm and the original JEditor both have: blame annotations, file
/// history, stash, cloning, jumping between changes, rolling back the change at the caret and the
/// side-by-side diff. Every one is a git command run in the background.
class GitExtras : public QObject {
    Q_OBJECT

public:
    GitExtras(QWidget* window, GitRepository* repository, std::function<CodeEditor*()> currentEditor,
              std::function<bool(std::function<void()>)> saveAll, std::function<void(const QString&)> openProject);

    void addActions(QMenu* menu);

    void toggleAnnotations(CodeEditor* editor);
    void showAffectedFiles(const QString& hash);
    bool prepareWrite(QObject* context, std::function<void()> retry);
    void showHistory(const QString& absolutePath);
    void showSideBySide(const QString& absolutePath, const QString& currentText, const QString& unifiedText);
    void jumpToChange(CodeEditor* editor, int direction);
    void rollbackLines(CodeEditor* editor, int line);
    void stash();
    void unstash();
    void cloneRepository();
    /// 某個提交裡一個檔案的並排差異 / The side-by-side diff of one file in a commit.
    void showCommitDiff(const QString& hash, const QString& relative, const QString& original = {});
    /// 目前的檔案和某個分支或某個版本比較 / Compare the current file with a branch or a revision.
    void compareWithBranch(CodeEditor* editor);
    void compareWithRevision(CodeEditor* editor);

signals:
    void log(const QString& text);
    void message(const QString& text);

private:
    void showCommit(const QString& hash);
    void compareWithRef(CodeEditor* editor, const QString& ref);
    void applyStash(const QString& name);
    bool requireRepository();

    QWidget* window_;
    GitRepository* repository_;
    std::function<CodeEditor*()> currentEditor_;
    std::function<bool(std::function<void()>)> saveAll_;
    std::function<void(const QString&)> openProject_;
};

}  // namespace je
