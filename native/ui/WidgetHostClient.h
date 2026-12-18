#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>

class QProcess;

namespace je {

/// 啟動並對話 JEditorWidgets（WebEngine 的元件視窗）。編輯器自己不載入 WebEngine。
/// Starts and talks to JEditorWidgets, the WebEngine widget windows. The editor itself never loads WebEngine.
class WidgetHostClient final : public QObject {
    Q_OBJECT

public:
    /// program 空白時用編輯器旁的輔助程式；測試可指定 / An empty program uses the helper beside the editor; tests may set one.
    explicit WidgetHostClient(QObject* parent = nullptr, QString program = {});
    ~WidgetHostClient() override;

    /// 編輯器旁有 webview/JEditorWidgets.exe 時才可用 / Available only when webview/JEditorWidgets.exe sits beside the editor.
    static QString helperPath();
    bool running() const { return process_ != nullptr; }
    void show(const QString& key, const QString& title, const QJsonObject& spec);
    /// 把核心的 comm 訊息轉給已開的元件視窗 / Pass a kernel comm message to the open widget windows.
    void forward(const QString& kind, const QJsonObject& content);
    void stop();
    /// 只在設了 JEDITOR_WIDGETS_TEST 的測試裡有效 / Honoured only in tests that set JEDITOR_WIDGETS_TEST.
    void evaluateForTest(const QString& key, const QString& script);

signals:
    void ready(const QString& key);
    void commSend(const QString& commId, const QJsonObject& data, const QJsonArray& buffers);
    void message(const QString& text);

private:
    bool start();
    void write(const QJsonObject& object);
    void readOutput();

    QString program_;
    QPointer<QProcess> process_;
    QByteArray buffer_;
};

}  // namespace je
