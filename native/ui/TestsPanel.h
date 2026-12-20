#pragma once

#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <QHash>
#include <QWidget>

#include <atomic>
#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QStackedWidget;
class QTabWidget;
class QTemporaryDir;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class ConsoleOutput;
class ConsoleProcess;

/// 每個執行設定有獨立的程序、測試報告與檢視。
/// Each configuration has its own process, report and view.
class TestConsole final : public QWidget {
    Q_OBJECT

public:
    explicit TestConsole(QWidget* parent);
    ~TestConsole() override;

    void run(const RunCommand& command);
    void stop();
    bool isRunning() const;
    void rerun();

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool running);
    /// 工作階段結束：通過與失敗（含錯誤）的數量，以及摘要（系統通知用）/ The session ended: the passed and
    /// failed (errors included) counts and the summary (for system notifications).
    void ended(int passed, int failed, const QString& summary);

private:
    enum class Phase { Idle, Preparing, Executing, LoadingReport, Displaying };

    QWidget* createToolbar();
    void start(QStringList targets = {});
    void launch(const TestInvocation& invocation);
    void rerunFailed();
    void runSelected();
    void onFinished(int exitCode, bool crashed, const QString& launchError);
    void finish(const QString& text);
    void applyFilter();
    void showPage(int page);
    void populateBatch();
    void showDetails();
    void activate(QTreeWidgetItem* item);
    QStringList selectedNodeIds() const;
    QString absolutePath(const QString& path) const;

    QToolButton* runAllButton_;
    QToolButton* rerunFailedButton_;
    QToolButton* runSelectedButton_;
    QToolButton* stopButton_;
    QLineEdit* filter_;
    QCheckBox* showPassed_;
    QLabel* summary_;
    QTreeWidget* tree_;
    QPlainTextEdit* details_;
    ConsoleOutput* output_;
    QStackedWidget* stack_;
    QToolButton* previous_;
    QToolButton* next_;
    QLabel* pageLabel_;
    QTimer* batch_;
    QTimer* filterTimer_;
    Phase phase_ = Phase::Idle;
    quint64 task_ = 0;
    ConsoleProcess* process_ = nullptr;
    std::shared_ptr<QTemporaryDir> directory_;
    RunCommand command_;
    QList<TestCaseResult> results_;
    TestRunSummary totals_;
    QStringList failed_;
    QString reportText_;
    std::shared_ptr<std::atomic_bool> cancel_;
    std::shared_ptr<std::atomic_bool> cancelFilter_;
    QList<int> visible_;
    QHash<QString, QTreeWidgetItem*> groups_;
    int page_ = 0;
    int inserted_ = 0;
};

/// 不同組態可以同時執行。相同組態正在執行時選中原來的分頁。
/// Distinct configurations run concurrently. Reopening a running one selects its existing tab.
class TestsPanel final : public QWidget {
    Q_OBJECT

public:
    explicit TestsPanel(QWidget* parent = nullptr);
    void run(const QString& title, const RunCommand& command);
    bool isRunning() const;
    QStringList runningTitles() const;
    void stopTitled(const QString& title);
    void stop();
    void rerun();

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool running);
    /// 某個分頁的測試結束了（系統通知用）/ A tab's test session ended (for system notifications).
    void sessionEnded(const QString& title, int passed, int failed, const QString& summary);

private:
    TestConsole* addConsole(const QString& title);
    QTabWidget* tabs_;
};

}  // namespace je
