#pragma once

#include "core/ConsoleVariables.h"
#include "core/DataView.h"

#include <QHash>
#include <QPointer>
#include <QProcessEnvironment>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class QAction;
class QFileSystemWatcher;
class QTemporaryDir;

namespace je {

class ConsoleVariablesPanel;
class TerminalWidget;

/// Python Console 的分頁：終端機裡跑專案直譯器，旁邊是變數窗格，上方的工具列切換 Show Variables 與 IPython。
/// The Python Console tab: the project interpreter runs in a terminal, the variables pane sits beside it and
/// the toolbar above toggles Show Variables and IPython.
///
/// 變數經由私有的暫存資料夾傳來（見 core/ConsoleBridge.py），不混在終端機輸出裡；讀檔在工作執行緒進行。
/// Variables arrive through a private temporary folder (see core/ConsoleBridge.py), never mixed into the
/// terminal output; the files are read on a worker thread.
class PythonConsolePage : public QWidget {
    Q_OBJECT

public:
    explicit PythonConsolePage(QWidget* parent = nullptr);
    ~PythonConsolePage() override;

    TerminalWidget* terminal() const { return terminal_; }
    ConsoleVariablesPanel* variables() const { return variables_; }
    /// 啟動主控台；通道建不起來時退回單純的 python -i，變數窗格保持空白。
    /// Start the console; without a channel it falls back to a plain python -i and the pane stays empty.
    void start(const QString& interpreter, const QString& workingDirectory, const QProcessEnvironment& environment);
    void setVariablesShown(bool shown);
    bool variablesShown() const;
    /// 通道資料夾；沒有通道時是空字串 / The channel folder, empty without a channel.
    QString channelFolder() const;
    /// 在資料檢視裡開啟一個變數 / Open a variable in the Data View.
    void openDataView(const ConsoleVariablePath& path, const QString& title);
    /// 向橋接要一個資料視窗；回覆在 context 還在時交給 handler。
    /// Ask the bridge for a data window; the answer goes to handler while context still exists.
    void requestData(const ConsoleVariablePath& path, const DataRequest& request, QObject* context,
                     std::function<void(const DataWindow&)> handler);

signals:
    /// 一個敘述跑完、新的摘要到了：開著的資料檢視重新載入 / A statement finished and a new snapshot arrived:
    /// open Data View tabs reload.
    void snapshotArrived();

private:
    struct PendingData {
        QPointer<QObject> context;
        std::function<void(const DataWindow&)> handler;
    };

    QWidget* createToolBar();
    bool prepareChannel();
    void writeEnabledFlag(bool enabled);
    qint64 sendRequest(const ConsoleVariablePath& path);
    qint64 sendSetRequest(const ConsoleVariablePath& path, const QString& value);
    void readChannel();
    void applyUpdate(const ConsoleChannelUpdate& update);
    void applyData(const QList<DataWindow>& answers);
    void failPendingData(const QString& message);

    TerminalWidget* terminal_;
    ConsoleVariablesPanel* variables_;
    QAction* showVariables_ = nullptr;
    QAction* useIPython_ = nullptr;
    QFileSystemWatcher* watcher_;
    std::unique_ptr<QTemporaryDir> channel_;
    qint64 lastSequence_ = 0;
    qint64 nextRequest_ = 1;
    QHash<qint64, PendingData> dataPending_;
    bool reading_ = false;
    bool readAgain_ = false;
};

}  // namespace je
