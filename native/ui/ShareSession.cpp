#include "ui/ShareSession.h"

#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/McpBridge.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>

#include <array>

namespace je {

namespace {

constexpr qsizetype kSecretWords = 8;
constexpr int kStopTimeoutMs = 3000;
// 快照最大約 3 MB；留餘裕給 JSON 跳脫 / A snapshot is at most about 3 MB; leave room for JSON escaping.
constexpr qsizetype kMaxLine = 8 * 1024 * 1024;
constexpr qsizetype kMaxCommand = 4 * 1024 * 1024 - 1024;
constexpr int kHostSite = 0;
constexpr qsizetype kMaxName = 64;

TextOps opsFor(const DocumentChange& change) {
    TextOps ops;
    if (!change.removedText.isEmpty()) {
        ops.append({TextOp::Kind::Delete, change.position, {}, static_cast<int>(change.removedText.size())});
    }
    if (!change.insertedText.isEmpty()) {
        ops.append({TextOp::Kind::Insert, change.position, change.insertedText, 0});
    }
    return ops;
}

QByteArray randomSecret() {
    std::array<quint32, kSecretWords> words{};
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    return QByteArray(reinterpret_cast<const char*>(words.data()), static_cast<qsizetype>(sizeof(words)));
}

}  // namespace

ShareSession::ShareSession(QObject* parent) : QObject(parent) {}

ShareSession::~ShareSession() {
    finished_ = true;
    stop();
}

ShareSession* ShareSession::host(CodeEditor* editor, const QString& name, QString* error, QObject* parent) {
    if (editor == nullptr || editor->isLoading() || editor->isReadOnly() || editor->isLargeFile()) {
        *error = tr("Only a fully loaded, editable file can be shared.");
        return nullptr;
    }
    const QString text = editor->mirror()->text();
    if (text.size() > kMaxSharedChars) {
        *error = tr("The file is too large to share.");
        return nullptr;
    }
    auto* session = new ShareSession(parent);
    session->host_.emplace(text);
    session->shadow_ = text;
    session->name_ = name.left(kMaxName);
    session->fileName_ = editor->displayName();
    session->secret_ = randomSecret();
    session->bindEditor(editor);
    const QJsonObject config{{"mode", "host"}, {"port", 0}, {"secret", QString::fromLatin1(session->secret_.toHex())}};
    if (!session->startHelper(config, error)) {
        delete session;
        return nullptr;
    }
    return session;
}

ShareSession* ShareSession::join(const ShareInvitation& invitation, const QString& name, QString* error, QObject* parent) {
    auto* session = new ShareSession(parent);
    session->name_ = name.left(kMaxName);
    session->secret_ = invitation.secret;
    const QJsonObject config{{"mode", "guest"},
                             {"address", invitation.host},
                             {"port", invitation.port},
                             {"secret", QString::fromLatin1(invitation.secret.toHex())},
                             {"name", session->name_}};
    if (!session->startHelper(config, error)) {
        delete session;
        return nullptr;
    }
    return session;
}

bool ShareSession::startHelper(const QJsonObject& config, QString* error) {
    const QString helper = McpBridge::helperPath(QStringLiteral("JEditorShare.exe"));
    if (helper.isEmpty()) {
        *error = tr("JEditorShare.exe was not found next to the editor.");
        return false;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(helper);
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::readyReadStandardOutput, this, &ShareSession::readOutput);
    connect(process, &QProcess::finished, this, [this] { finish(tr("The session ended.")); });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError failure) {
        if (failure == QProcess::FailedToStart) {
            finish(tr("JEditorShare.exe could not be started."));
        }
    });
    process->start();
    process->write(QJsonDocument(config).toJson(QJsonDocument::Compact) + '\n');
    return true;
}

QStringList ShareSession::participants() const {
    if (!isHost()) {
        return guestPeople_;
    }
    QStringList names{name_};
    names += people_.values();
    return names;
}

void ShareSession::readOutput() {
    buffer_ += process_->readAllStandardOutput();
    if (buffer_.size() > kMaxLine) {
        finish(tr("The session sent too much data and was closed."));
        return;
    }
    qsizetype end = -1;
    while (!finished_ && (end = buffer_.indexOf('\n')) >= 0) {
        const QJsonObject message = QJsonDocument::fromJson(buffer_.left(end)).object();
        buffer_.remove(0, end + 1);
        if (isHost()) {
            handleHost(message);
        } else {
            handleGuest(message);
        }
    }
}

// 主持人收到的事件：開始聽連線、有人加入、有人離開、有人送來編輯
// Host events: listening, someone joined, someone left, someone sent an edit.
void ShareSession::handleHost(const QJsonObject& message) {
    if (message.contains("listening")) {
        for (const auto& value : message.value("addresses").toArray()) {
            addresses_.append(value.toString());
        }
        const QString address = addresses_.isEmpty() ? QStringLiteral("127.0.0.1") : addresses_.first();
        invitation_ = shareInvitation({address, static_cast<quint16>(message.value("listening").toInt()), secret_});
        emit ready();
    } else if (message.contains("error")) {
        finish(tr("The session could not listen for connections."));
    } else if (message.contains("join")) {
        const int site = message.value("join").toInt();
        people_.insert(site, message.value("name").toString().left(kMaxName));
        sendToHelper({{"to", site},
                      {"msg", QJsonObject{{"type", "snapshot"}, {"site", site}, {"revision", host_->revision()},
                                          {"name", fileName_}, {"text", shadow_}}}});
        broadcastPeople();
    } else if (message.contains("leave")) {
        people_.remove(message.value("leave").toInt());
        broadcastPeople();
    } else if (message.contains("from")) {
        hostEdit(message.value("from").toInt(), message.value("msg").toObject());
    }
}

void ShareSession::hostEdit(int site, const QJsonObject& message) {
    const auto ops = textOpsFromJson(message.value("ops").toArray());
    const auto applied = ops && message.value("type").toString() == QLatin1String("edit")
                             ? host_->receive(site, message.value("base").toInt(-1), *ops)
                             : std::nullopt;
    if (!applied) {
        // 送來無法套用的操作就請對方離開，其他人的文件不受影響
        // An edit that cannot apply removes its sender; everyone else's document is unaffected.
        sendToHelper({{"kick", site}});
        return;
    }
    applyRemote(*applied);
    sendToHelper({{"to", 0},
                  {"msg", QJsonObject{{"type", "edit"}, {"site", site}, {"revision", host_->revision()}, {"ops", textOpsToJson(*applied)}}}});
}

// 參與者收到的事件：快照、別人（或自己被確認）的編輯、名單、結束
// Guest events: the snapshot, edits (others' or our own acknowledged), the people list, and the end.
void ShareSession::handleGuest(const QJsonObject& envelope) {
    if (envelope.contains("closed")) {
        finish(tr("Disconnected from the host: %1").arg(envelope.value("closed").toString()));
        return;
    }
    const QJsonObject message = envelope.value("msg").toObject();
    const QString type = message.value("type").toString();
    if (type == QLatin1String("snapshot") && !client_) {
        const QString text = message.value("text").toString();
        client_.emplace(message.value("site").toInt(), message.value("revision").toInt());
        shadow_ = text;
        fileName_ = message.value("name").toString();
        emit snapshotReceived(fileName_, text);
    } else if (type == QLatin1String("edit")) {
        guestEdit(message);
    } else if (type == QLatin1String("people")) {
        guestPeople_.clear();
        for (const auto& value : message.value("names").toArray()) {
            guestPeople_.append(value.toString().left(kMaxName));
        }
        emit participantsChanged();
    } else if (type == QLatin1String("end")) {
        finish(tr("The host ended the session."));
    }
}

void ShareSession::guestEdit(const QJsonObject& message) {
    const int revision = message.value("revision").toInt();
    // 快照之前或已包含在快照裡的編輯不用再套 / Edits before or included in the snapshot are already applied.
    if (!client_ || revision <= client_->revision()) {
        return;
    }
    const auto ops = textOpsFromJson(message.value("ops").toArray());
    if (!ops) {
        finish(tr("The host sent an edit this editor could not read."));
        return;
    }
    const auto incoming = client_->serverOps(message.value("site").toInt(), revision, *ops);
    applyRemote(incoming.apply);
    if (incoming.send && !finished_) {
        sendToHelper({{"msg", QJsonObject{{"type", "edit"}, {"base", incoming.send->base}, {"ops", textOpsToJson(incoming.send->ops)}}}});
    }
}

void ShareSession::localChange(const TextOps& ops) {
    if (finished_ || ops.isEmpty()) {
        return;
    }
    if (!applyTextOps(shadow_, ops) || shadow_.size() > kMaxSharedChars) {
        finish(tr("The shared file is out of sync or too large; the session was closed."));
        return;
    }
    if (host_) {
        if (!host_->receive(kHostSite, host_->revision(), ops)) {
            finish(tr("The shared file is out of sync; the session was closed."));
            return;
        }
        sendToHelper({{"to", 0},
                      {"msg", QJsonObject{{"type", "edit"}, {"site", kHostSite}, {"revision", host_->revision()}, {"ops", textOpsToJson(ops)}}}});
    } else if (client_) {
        if (const auto out = client_->localEdit(ops)) {
            sendToHelper({{"msg", QJsonObject{{"type", "edit"}, {"base", out->base}, {"ops", textOpsToJson(out->ops)}}}});
        }
    }
}

// 遠端的編輯直接改文件；游標會自己跟著移動。之後比對影子副本，確定兩邊一致
// Remote edits change the document directly and the caret follows by itself. The shadow copy is compared afterwards.
void ShareSession::applyRemote(const TextOps& ops) {
    if (ops.isEmpty()) {
        return;
    }
    if (!applyTextOps(shadow_, ops)) {
        finish(tr("The shared file is out of sync; the session was closed."));
        return;
    }
    if (!editor_) {
        return;
    }
    applying_ = true;
    QTextCursor cursor(editor_->document());
    cursor.beginEditBlock();
    for (const TextOp& op : ops) {
        cursor.setPosition(op.position);
        if (op.kind == TextOp::Kind::Insert) {
            cursor.insertText(op.text);
        } else {
            cursor.setPosition(op.position + op.length, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
        }
    }
    cursor.endEditBlock();
    applying_ = false;
    if (editor_->mirror()->text() != shadow_) {
        finish(tr("The shared file is out of sync; the session was closed."));
    }
}

void ShareSession::attach(CodeEditor* editor) {
    if (editor == nullptr || finished_ || isHost()) {
        return;
    }
    if (editor->mirror()->text() != shadow_) {
        applying_ = true;
        QTextCursor cursor(editor->document());
        cursor.select(QTextCursor::Document);
        cursor.insertText(shadow_);
        applying_ = false;
    }
    bindEditor(editor);
}

void ShareSession::bindEditor(CodeEditor* editor) {
    editor_ = editor;
    DocumentMirror* mirror = editor->mirror();
    connect(mirror, &DocumentMirror::changed, this, [this](const DocumentChange& change) {
        if (!applying_) {
            localChange(opsFor(change));
        }
    });
    // 整份重讀時當成「全刪再插入」/ A full reread counts as deleting everything and inserting the new text.
    connect(mirror, &DocumentMirror::reset, this, [this, mirror] {
        if (!applying_ && mirror->text() != shadow_) {
            localChange({{TextOp::Kind::Delete, 0, {}, static_cast<int>(shadow_.size())}, {TextOp::Kind::Insert, 0, mirror->text(), 0}});
        }
    });
    connect(editor, &QObject::destroyed, this, [this] { finish(tr("The shared tab was closed.")); });
}

void ShareSession::sendToHelper(const QJsonObject& command) {
    const QByteArray line = QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n';
    if (line.size() > kMaxCommand) {
        finish(tr("An edit was too large to share; the session was closed."));
        return;
    }
    if (process_) {
        process_->write(line);
    }
}

void ShareSession::broadcastPeople() {
    sendToHelper({{"to", 0}, {"msg", QJsonObject{{"type", "people"}, {"names", QJsonArray::fromStringList(participants())}}}});
    emit participantsChanged();
}

void ShareSession::stop() {
    if (!process_) {
        return;
    }
    if (host_) {
        sendToHelper({{"to", 0}, {"msg", QJsonObject{{"type", "end"}}}});
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    // 已結束或沒能啟動的程序不會再發出 finished，直接釋放，否則會一直留著
    // A helper that already ended or never started emits no further finished; release it now or it leaks.
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    process->closeWriteChannel();
    QTimer::singleShot(kStopTimeoutMs, process, &QProcess::kill);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->setParent(nullptr);
}

void ShareSession::end() {
    finish(isHost() ? tr("You ended the session.") : tr("You left the session."));
}

void ShareSession::finish(const QString& reason) {
    if (finished_) {
        return;
    }
    finished_ = true;
    stop();
    if (editor_) {
        editor_->mirror()->disconnect(this);
        editor_->disconnect(this);
    }
    emit ended(reason);
}

}  // namespace je
