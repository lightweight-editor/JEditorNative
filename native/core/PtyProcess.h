#pragma once

#include "core/VtScreen.h"

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace je {

/// 依 Windows 的 CommandLineToArgvW 規則把參數清單接成一行命令（必要時加引號、跳脫反斜線）。
/// Join an argument list into one command line by Windows' CommandLineToArgvW rules (quoting and
/// escaping backslashes where needed), so no shell is ever involved.
QString windowsCommandLine(const QStringList& arguments);

class PtySession;

/// 每次啟動各有獨立的程序、輸入佇列和終端機狀態，介面只接收不可變的快照。
/// Each launch owns its process, input queue and terminal state. The UI receives immutable snapshots.
class PtyProcess : public QObject {
    Q_OBJECT

public:
    explicit PtyProcess(QObject* parent = nullptr);
    ~PtyProcess() override;

    PtyProcess(const PtyProcess&) = delete;
    PtyProcess& operator=(const PtyProcess&) = delete;

    static constexpr qsizetype kInputLimit = 1024 * 1024;

    /// 未指定命令時在背景選擇預設殼層。已排程的啟動失敗會送出 startFailed 和 finished(-1)。
    /// A nullopt selects the default shell on the worker. A scheduled launch failure emits startFailed and finished(-1).
    bool start(const std::optional<QStringList>& command, const QString& workingDirectory,
               const QProcessEnvironment& environment, int columns, int rows, QString* error);
    bool write(const QByteArray& bytes);
    void resize(int columns, int rows);
    void terminate();
    bool isRunning() const;
    /// 終端機裡第一個程式的編號，沒有在執行時是 0 / The number of the program started in the terminal, or 0 while none runs.
    qint64 processId() const;

signals:
    void screenChanged(const std::shared_ptr<const VtScreen>& screen, DirtyRegion dirty);
    void startFailed(const QString& error);
    void finished(int exitCode);

private:
    QPointer<PtySession> session_;
    quint64 generation_ = 0;
};

}  // namespace je
