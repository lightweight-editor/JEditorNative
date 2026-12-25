#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>

class QProcess;
class QProcessEnvironment;

namespace je {

/// 需要時才啟動的輔助程式（JEditorMedia、JEditorBrowser…），以 stdin 的 JSON 行下指令。
/// 這個物件刪除時關掉輔助程式的輸入讓它自己結束，三秒內沒結束才強制結束；輔助程式結束後下一個指令再重新啟動。
/// A helper program started on demand (JEditorMedia, JEditorBrowser…) and given commands as JSON lines on stdin.
/// Deleting this object closes the helper's input so it ends by itself, killing it only after three seconds; once
/// the helper has ended, the next command starts it again.
class HelperProcess final : public QObject {
    Q_OBJECT

public:
    explicit HelperProcess(QString program, QObject* parent = nullptr);
    ~HelperProcess() override;

    /// 依序寫出指令，必要時先啟動。程式不在或啟動失敗回傳假 / Writes the commands in order, starting the helper
    /// first when needed. False when the program is missing or fails to start.
    bool send(const QList<QJsonObject>& commands);
    bool running() const;

    /// 給輔助程式的環境：開自己的視窗要真正的平台外掛，也不能載入別的 Qt（例如桌面環境設的 QT_PLUGIN_PATH）的外掛
    /// The environment for helpers: their own window needs the real platform plugin, and plugins of another Qt (from a
    /// desktop's QT_PLUGIN_PATH, for one) must not load.
    static QProcessEnvironment environment();

signals:
    /// 輔助程式剛啟動就異常結束（缺系統函式庫、系統不允許沙箱…），已送的指令沒有作用，呼叫端要改用別的方式。
    /// send() 直接回傳假時不會發出。
    /// The helper ended abnormally right after starting (a missing system library, a sandbox the system forbids…), so
    /// the commands had no effect and the caller should fall back. Not emitted when send() itself returned false.
    void failed();
    /// 輔助程式在標準輸出寫了一行 JSON / The helper wrote a line of JSON to its standard output.
    void received(const QJsonObject& message);

private:
    bool start();
    void read();

    QString program_;
    QPointer<QProcess> process_;
    QElapsedTimer sinceStart_;
};

}  // namespace je
