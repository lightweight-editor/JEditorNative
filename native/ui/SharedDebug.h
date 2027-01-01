#pragma once

#include "ui/DebugSession.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QDialog;
class QWidget;

namespace je {

class DebugPanel;

struct DebugExpectation {
    QString name;
    QString type;
    QString value;
    QString operation;

    QString comparison(const DebugVariable& actual) const;
};

struct DebugStop {
    qint64 process;
    int thread;
    int frame;
    QList<DebugFrame> stack;
    QList<QPair<QString, QString>> values;
    PytestDebugStep pytest;

    bool sameFrame(const DebugStop& other) const;
};

/// 人和 AI 用戶端共用同一個偵錯工作階段時，由誰控制。用戶端開始的由它控制，直到人按「接手」；人開始的由人控制，除非交給它。
/// 控制權在人手上時，用戶端仍可查看，但不能繼續、逐步執行或求值。
/// Who controls a debug session that the user and an AI client share. A client controls what it started until the user takes over;
/// the user controls their own sessions unless they hand one over. While the user has control a client may still look, but not
/// continue, step or evaluate.
class SharedDebug final : public QObject {
    Q_OBJECT

public:
    SharedDebug(DebugSession* session, QObject* parent);

    /// 用戶端要開始一個工作階段；指令準備好之前就算 / A client is about to start a session; this counts before its command is ready.
    void begin();
    /// 還沒開始就失敗 / It failed before it started.
    void abandon(const QString& reason);
    void takeOver();
    void handBack();

    bool isActive() const { return preparing_ || session_->isActive(); }
    bool clientControls() const { return client_; }
    /// 目前或上一個工作階段是用戶端開始的：失敗時不跳出對話框 / A client started the current or last session: failures open no dialog.
    bool startedByClient() const { return startedByClient_; }
    /// 用戶端現在不能控制的原因；可以控制時是空的 / Why a client cannot control the session now; empty when it can.
    QString refusal() const;

    /// 等到程式停下、工作階段結束、控制權改變或時間到 / Waits until the program stops, the session ends, control changes or time is up.
    void wait(int milliseconds, QObject* context, std::function<void()> done);
    /// 狀態、呼叫堆疊、這一層的變數，以及上次之後的輸出。frame 是 -1 時取第一個有原始碼的一層。
    /// The state, the call stack, one frame's variables and the output since the last time. A frame of -1 is the first with a source.
    void describe(int frame, const QString& root, QObject* context, std::function<void(const QString&)> done);
    /// 停在哪裡：原因、呼叫堆疊與變數，給人交給代理用；不影響用戶端下次讀到的輸出
    /// Where the program is stopped, for the user to hand to an agent: the reason, call stack and variables. The output that a client reads next
    /// stays.
    void describeStop(const QString& root, QObject* context, std::function<void(const QString&)> done);
    /// 第一個有原始碼的一層 / The first frame with a source.
    int topFrame() const;

    QDialog* chooseStop(DebugPanel* panel, const QString& root);
    std::function<bool()> stopCurrent() const;
    bool hasRememberedStop() const { return !history_.isEmpty(); }
    static QString stepText(const PytestDebugStep& step);
    void setExpectation(DebugExpectation expected);
    void clearComparison();

    /// 偵錯視窗上方的說明與「接手」「交還」按鈕 / The explanation above the debug window with its Take Over and Hand Back buttons.
    QWidget* createBar(QWidget* parent);
    /// 有用戶端連著而且可以執行程式碼時，才問人要不要交給它 / Offer to hand over only while a client is connected and may run code.
    void setClientAvailable(bool available);

signals:
    void controlChanged();
    void failureActivated(const QString& path, int line);
    void stopChosen(const QString& text);
    void stopExpired(bool ended);

private:
    void forgetStops();
    void setControl(bool client);
    QWidget* createStepBar(QWidget* parent);
    bool isSettled() const;
    QString stateText() const;
    QString stackText(int frame, const QString& root) const;
    void describeFrame(int frame, const QString& root, QObject* context, std::function<void(const QString&)> done);

    DebugSession* session_;
    quint64 stopRevision_ = 0;
    QList<DebugStop> history_;
    DebugExpectation expected_;
    quint64 lastRemembered_ = 0;
    QPointer<QDialog> picker_;
    bool client_ = false;
    bool startedByClient_ = false;
    /// 人從用戶端手上接過來的 / The user took control from a client.
    bool taken_ = false;
    bool preparing_ = false;
    bool available_ = false;
    QString ending_;
    QString output_;
};

}  // namespace je
