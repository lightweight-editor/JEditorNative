#pragma once

#include "core/AnsiText.h"
#include "core/RunConfig.h"

#include <QObject>
#include <QFuture>

#include <memory>

class QTemporaryDir;

namespace je {

/// 讓報告目錄活到程序和報告讀取都結束，建立與清理均在背景完成。
/// The directory outlives both the process and its reader. Creation and retirement run off-thread.
using ConsoleDirectory = std::shared_ptr<QTemporaryDir>;
QFuture<ConsoleDirectory> createConsoleDirectory(const QString& prefix);

/// 工作執行緒已解碼的片段。進度列的回車指令和顏色可跨越原始讀取邊界。
/// Decoded on the I/O thread. Progress-line overwrites and colours can span multiple reads.
struct ConsoleSpan {
    QString text;
    AnsiStyle style;
    bool error;
    bool replaceLine;
};

/// 把 values 換成 •••，例如經由環境變數帶進去的密碼 / Replaces values with •••, such as a password handed over in a variable.
QString withoutValues(QString text, const QStringList& values);

struct ConsoleQueue;

/// command.remote 有主機時在那台主機上執行，directory 裡的檔案跟著過去，報告跑完再取回 directory。
/// With a host in command.remote the program runs there: the files of directory travel along and the reports come back
/// into directory afterwards.
/// 每個物件負責一次執行。子程序共用 I/O 執行緒，各有獨立且有上限的輸出佇列。
/// One execution per object. Processes share an I/O thread and keep independent bounded output queues.
class ConsoleProcess final : public QObject {
    Q_OBJECT

public:
    explicit ConsoleProcess(const RunCommand& command, QObject* parent, ConsoleDirectory directory = {});
    void clearOutput();
    /// 從 start 到 finished 的時間，不含 GUI 排隊或顯示輸出的延遲。未結束時為 -1。
    /// Timed on the I/O thread from start to finished, excluding GUI backlog. -1 until exit.
    qint64 elapsedNanoseconds() const;

signals:
    void writeInput(const QByteArray& bytes);
    void stop();
    void received(const QList<ConsoleSpan>& spans, bool truncated);
    void finished(int exitCode, bool crashed, const QString& launchError);

private:
    void drain();

    std::shared_ptr<ConsoleQueue> queue_;
};

}  // namespace je
