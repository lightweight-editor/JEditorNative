#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>

class QProcess;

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

private:
    bool start();

    QString program_;
    QPointer<QProcess> process_;
};

}  // namespace je
