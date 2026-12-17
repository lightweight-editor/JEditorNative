#pragma once

#include "core/AnsiText.h"
#include "core/RunConfig.h"

#include <QObject>

#include <memory>

namespace je {

/// 工作執行緒已解碼的片段。進度列的回車指令和顏色可跨越原始讀取邊界。
/// Decoded on the I/O thread. Progress-line overwrites and colours can span multiple reads.
struct ConsoleSpan {
    QString text;
    AnsiStyle style;
    bool error;
    bool replaceLine;
};

struct ConsoleQueue;

/// 每個物件負責一次執行。子程序共用 I/O 執行緒，各有獨立且有上限的輸出佇列。
/// One execution per object. Processes share an I/O thread and keep independent bounded output queues.
class ConsoleProcess final : public QObject {
    Q_OBJECT

public:
    explicit ConsoleProcess(const RunCommand& command, QObject* parent);
    void clearOutput();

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
