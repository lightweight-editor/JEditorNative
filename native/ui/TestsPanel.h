#pragma once

#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <QProcess>
#include <QStringDecoder>
#include <QWidget>

#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTemporaryDir;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// PyCharm 的測試執行器：以 pytest 執行，讀 JUnit XML 結果，依檔案 › 類別 › 測試列出，
/// 可重跑失敗的、跑選取的、篩選與隱藏通過的；選失敗的測試會顯示追蹤訊息，雙擊跳到出錯的那一行。
/// PyCharm's test runner: runs pytest, reads the JUnit XML results and lists them by file › class ›
/// test, with Rerun Failed, Run Selected, a filter and a "show passed" toggle; selecting a failure
/// shows its traceback and a double-click jumps to the failing line.
class TestsPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxOutputLines = 20000;

    explicit TestsPanel(QWidget* parent = nullptr);
    ~TestsPanel() override;

    /// 執行一個 pytest 指令（程式、參數、環境照執行設定組好）；之後的重跑都以它為準。
    /// Run a pytest command (program, arguments and environment built as for a run configuration);
    /// later reruns start from it.
    void run(const QString& title, const RunCommand& command);
    void stop();
    bool isRunning() const;
    QString runningTitle() const { return isRunning() ? title_ : QString(); }
    /// 用上次的設定把全部測試再跑一次（Shift+Alt+R）/ Run all tests again with the last settings (Shift+Alt+R).
    void rerun();

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool running);

private:
    QWidget* createToolbar();
    void start(const QStringList& pytestArguments);
    void rerunFailed();
    void runSelected();
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void populate();
    QTreeWidgetItem* groupItem(QTreeWidgetItem* parent, const QString& text);
    void applyFilter();
    void showDetails();
    void activate(QTreeWidgetItem* item);
    QStringList selectedNodeIds() const;
    QString absolutePath(const QString& path) const;
    void appendOutput(const QString& text);

    QToolButton* runAllButton_;
    QToolButton* rerunFailedButton_;
    QToolButton* runSelectedButton_;
    QToolButton* stopButton_;
    QLineEdit* filter_;
    QCheckBox* showPassed_;
    QLabel* summary_;
    QTreeWidget* tree_;
    QPlainTextEdit* details_;
    QProcess* process_ = nullptr;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    std::unique_ptr<QTemporaryDir> directory_;
    RunCommand command_;
    QString title_;
    QList<TestCaseResult> results_;
    QString output_;
};

}  // namespace je
