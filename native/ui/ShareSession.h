#pragma once

#include "core/SharedText.h"

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QPointer>

#include <optional>

class QProcess;

namespace je {

class CodeEditor;
struct DocumentChange;

/// 共同編輯工作階段（Code With Me）：主持人分享一個分頁，參與者在自己的分頁裡同步編輯。
/// 網路由 JEditorShare 輔助程式處理，這裡只交換 JSON 行並把操作套到編輯器。
/// A shared-editing session (Code With Me): the host shares one tab and guests edit it live in their own tab.
/// JEditorShare handles the network; this class only exchanges JSON lines and applies operations to the editor.
class ShareSession final : public QObject {
    Q_OBJECT

public:
    static constexpr qsizetype kMaxSharedChars = 1000000;

    /// 分享這個分頁；失敗時回傳空指標並說明原因 / Share this tab; nullptr with a reason on failure.
    static ShareSession* host(CodeEditor* editor, const QString& name, QString* error, QObject* parent);
    static ShareSession* join(const ShareInvitation& invitation, const QString& name, QString* error, QObject* parent);
    ~ShareSession() override;

    bool isHost() const { return host_.has_value(); }
    /// 主持人開始聽連線後才有 / Available once the host is listening.
    QString invitation() const { return invitation_; }
    QStringList addresses() const { return addresses_; }
    QStringList participants() const;
    CodeEditor* editor() const { return editor_; }
    /// 參與者收到快照、開好分頁後接上 / A guest attaches its tab after the snapshot has been opened.
    void attach(CodeEditor* editor);
    /// 自己結束或離開；會發出 ended / End or leave the session yourself; emits ended.
    void end();

signals:
    void ready();
    void snapshotReceived(const QString& fileName, const QString& text);
    void participantsChanged();
    void ended(const QString& reason);

private:
    explicit ShareSession(QObject* parent);
    bool startHelper(const QJsonObject& config, QString* error);
    void readOutput();
    void handleHost(const QJsonObject& message);
    void handleGuest(const QJsonObject& message);
    void hostEdit(int site, const QJsonObject& message);
    void guestEdit(const QJsonObject& message);
    void localChange(const TextOps& ops);
    void applyRemote(const TextOps& ops);
    void bindEditor(CodeEditor* editor);
    void sendToHelper(const QJsonObject& command);
    void broadcastPeople();
    void stop();
    void finish(const QString& reason);

    QPointer<QProcess> process_;
    QByteArray buffer_;
    QByteArray secret_;
    QPointer<CodeEditor> editor_;
    QString shadow_;
    bool applying_ = false;
    bool finished_ = false;
    std::optional<SharedHostDocument> host_;
    std::optional<SharedClientDocument> client_;
    QString name_;
    QString fileName_;
    QString invitation_;
    QStringList addresses_;
    QMap<int, QString> people_;
    QStringList guestPeople_;
};

}  // namespace je
