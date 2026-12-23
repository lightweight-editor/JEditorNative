#pragma once

#include "core/PerfScript.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

#include <functional>

class QMainWindow;

namespace je {

class CodeEditor;

struct PerfResult {
    QString step;
    qint64 milliseconds = 0;
    qint64 memoryBytes = -1;
    /// budgetedMemoryUsage 的值 / The value of budgetedMemoryUsage.
    qint64 budgetedBytes = -1;
    QString problem;
};

/// 在真正的視窗裡一步一步執行效能腳本：開檔、移動游標、打字（送出真的按鍵事件）、觸發動作、等背景工作。
/// Runs a performance script step by step in the real window: open files, move the caret, type (real key events),
/// trigger actions and wait for background jobs.
class PerfRunner final : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<CodeEditor*(const QString& path)> openFile;
        std::function<CodeEditor*()> currentEditor;
        QString projectRoot;
    };
    PerfRunner(QMainWindow* window, Hooks hooks, QObject* parent = nullptr);
    void run(const PerfScript& script);
    static QString report(const QList<PerfResult>& results);
    /// 給 CI 讀的報告 / The report for CI to read.
    static QByteArray jsonReport(const QList<PerfResult>& results);

signals:
    void finished(const QList<je::PerfResult>& results);

private:
    void next();
    void complete(const QString& problem = {});
    void openFile(const PerfStep& step);
    void typeText(const QString& text, qsizetype index);
    void waitForBackground(qint64 deadline);
    bool trigger(const QString& name);

    QPointer<QMainWindow> window_;
    Hooks hooks_;
    QList<PerfStep> steps_;
    QList<PerfResult> results_;
    qsizetype index_ = 0;
    QElapsedTimer timer_;
};

}  // namespace je
