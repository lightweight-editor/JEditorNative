// JEditorShare：共同編輯的網路端。主持人模式在區網聽連線，參與者模式連到主持人；之間的訊框都以 AES-256-GCM 加密。
// 與編輯器之間是 stdin／stdout 的 JSON 行，編輯器本身不載入 QtNetwork。
// JEditorShare: the network side of shared editing. Host mode listens on the LAN and guest mode connects to a
// host; frames between them are AES-256-GCM encrypted. The editor talks to it in JSON lines on stdin and
// stdout, so the editor never loads QtNetwork.
#include "core/SecureChannel.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QPointer>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <array>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr int kMaxGuests = 16;
constexpr qsizetype kSecretBytes = 32;
constexpr int kShutdownMs = 500;
// 連上卻一直不送 hello 的連線會佔住名額，讓真正的參與者進不來；逾時就斷線
// A connection that never sends its hello would hold a slot and lock real guests out, so it is dropped after this.
constexpr int kHelloTimeoutMs = 15000;

// 區網上可用的 IPv4 位址，讓編輯器組成邀請碼 / The LAN's IPv4 addresses, for the editor to build an invitation.
QJsonArray lanAddresses() {
    QJsonArray addresses;
    for (const QNetworkInterface& face : QNetworkInterface::allInterfaces()) {
        const auto flags = face.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : face.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                addresses.append(entry.ip().toString());
            }
        }
    }
    return addresses;
}

void toEditor(const QJsonObject& object) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

QByteArray randomSalt() {
    std::array<quint32, je::SecureChannel::kSaltBytes / sizeof(quint32)> words{};
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    return QByteArray(reinterpret_cast<const char*>(words.data()), static_cast<qsizetype>(sizeof(words)));
}

// 一條加密連線：先交換明文的鹽，之後每個訊框都加密 / One encrypted connection: salts in the clear, then every frame encrypted.
struct Link {
    QPointer<QTcpSocket> socket;
    QByteArray buffer;
    QByteArray ownSalt = randomSalt();
    std::unique_ptr<je::SecureChannel> channel;
    int id = 0;
    bool joined = false;

    void send(const QJsonObject& message) {
        if (socket && channel) {
            if (const auto frame = channel->seal(QJsonDocument(message).toJson(QJsonDocument::Compact))) {
                socket->write(*frame);
            }
        }
    }
};

class Share final : public QObject {
public:
    Share(QJsonObject config) : config_(std::move(config)), secret_(QByteArray::fromHex(config_.value("secret").toString().toLatin1())) {}

    bool start() {
        if (secret_.size() != kSecretBytes) {
            return false;
        }
        if (config_.value("mode").toString() == QLatin1String("host")) {
            connect(&server_, &QTcpServer::newConnection, this, &Share::accept);
            if (!server_.listen(QHostAddress::Any, static_cast<quint16>(config_.value("port").toInt()))) {
                return false;
            }
            toEditor({{"listening", server_.serverPort()}, {"addresses", lanAddresses()}});
            return true;
        }
        auto* socket = new QTcpSocket(this);
        auto link = std::make_shared<Link>();
        link->socket = socket;
        guest_ = link;
        connect(socket, &QTcpSocket::connected, this, [socket, link] { socket->write(je::secureHello(link->ownSalt)); });
        connect(socket, &QTcpSocket::readyRead, this, [this, link] { readGuest(*link); });
        connect(socket, &QTcpSocket::disconnected, this, [] { toEditor({{"closed", "disconnected"}}); qApp->quit(); });
        connect(socket, &QTcpSocket::errorOccurred, this, [socket] {
            toEditor({{"closed", socket->errorString()}});
            qApp->quit();
        });
        socket->connectToHost(config_.value("address").toString(), static_cast<quint16>(config_.value("port").toInt()));
        return true;
    }

    // 編輯器的指令：主持人 {"to":id,"msg":…}（id 0 為全部）或 {"kick":id}；參與者 {"msg":…}
    // The editor's commands: host {"to":id,"msg":…} (id 0 means everyone) or {"kick":id}; guest {"msg":…}.
    void fromEditor(const QByteArray& line) {
        const QJsonObject command = QJsonDocument::fromJson(line).object();
        if (guest_) {
            guest_->send(command.value("msg").toObject());
            return;
        }
        const int target = command.value("to").toInt(command.value("kick").toInt());
        // 沒有待送資料時 disconnectFromHost 會立刻發出 disconnected，處理函式會從 links_ 移除連線；
        // 所以走訪複本，不直接走訪 links_。
        // With nothing left to write, disconnectFromHost emits disconnected at once and its handler removes the
        // link from links_, so iterate over a copy rather than links_ itself.
        const auto links = links_.values();
        for (const auto& link : links) {
            if (!link->joined || (target != 0 && link->id != target) || !link->socket) {
                continue;
            }
            if (command.contains("kick")) {
                link->socket->disconnectFromHost();
            } else {
                link->send(command.value("msg").toObject());
            }
        }
    }

    // 編輯器關閉輸入：先把還沒送出的資料寫完再斷線，然後結束
    // The editor closed our input: write what is still pending, disconnect, then exit.
    void shutdown() {
        // 走訪複本：斷線處理會同步移除 links_ 的項目 / Iterate over a copy: the disconnect handler removes entries at once.
        const auto links = links_.values();
        for (const auto& link : links) {
            if (link->socket) {
                link->socket->disconnectFromHost();
            }
        }
        if (guest_ && guest_->socket) {
            guest_->socket->disconnect(this);
            guest_->socket->disconnectFromHost();
        }
        QTimer::singleShot(kShutdownMs, qApp, &QCoreApplication::quit);
    }

private:
    void accept() {
        while (QTcpSocket* socket = server_.nextPendingConnection()) {
            if (links_.size() >= kMaxGuests) {
                socket->deleteLater();
                continue;
            }
            auto link = std::make_shared<Link>();
            link->socket = socket;
            link->id = nextId_++;
            links_.insert(link->id, link);
            connect(socket, &QTcpSocket::readyRead, this, [this, link] { readHost(*link); });
            QTimer::singleShot(kHelloTimeoutMs, socket, [link] {
                if (!link->joined && link->socket) {
                    // abort 不等待寫出：不讀資料的對方不能讓連線卡在關閉中 / abort skips the flush, so a peer that never reads cannot stall the close.
                    link->socket->abort();
                }
            });
            connect(socket, &QTcpSocket::disconnected, this, [this, link] {
                if (link->joined) {
                    toEditor({{"leave", link->id}});
                }
                links_.remove(link->id);
                link->socket->deleteLater();
            });
        }
    }

    // 主持人端：先收對方的鹽並回自己的鹽；第一個加密訊框必須是 hello，否則斷線
    // Host side: take the guest's salt and answer with our own. The first encrypted frame must be a hello, or the link closes.
    void readHost(Link& link) {
        link.buffer += link.socket->readAll();
        if (!link.channel) {
            bool invalid = false;
            const auto salt = je::takeSecureHello(link.buffer, &invalid);
            if (invalid) {
                link.socket->disconnectFromHost();
                return;
            }
            if (!salt) {
                return;
            }
            link.channel = std::make_unique<je::SecureChannel>(secret_, *salt, link.ownSalt, true);
            link.socket->write(je::secureHello(link.ownSalt));
        }
        for (auto opened = link.channel->open(link.buffer); opened.ready || opened.failed; opened = link.channel->open(link.buffer)) {
            const QJsonObject message = QJsonDocument::fromJson(opened.plaintext).object();
            if (opened.failed || (!link.joined && message.value("type").toString() != QLatin1String("hello"))) {
                link.socket->disconnectFromHost();
                return;
            }
            if (!link.joined) {
                link.joined = true;
                toEditor({{"join", link.id}, {"name", message.value("name").toString().left(64)}});
            } else {
                toEditor({{"from", link.id}, {"msg", message}});
            }
        }
    }

    void readGuest(Link& link) {
        link.buffer += link.socket->readAll();
        if (!link.channel) {
            bool invalid = false;
            const auto salt = je::takeSecureHello(link.buffer, &invalid);
            if (invalid || !salt) {
                if (invalid) {
                    link.socket->disconnectFromHost();
                }
                return;
            }
            link.channel = std::make_unique<je::SecureChannel>(secret_, link.ownSalt, *salt, false);
            link.send({{"type", "hello"}, {"name", config_.value("name").toString()}});
        }
        for (auto opened = link.channel->open(link.buffer); opened.ready || opened.failed; opened = link.channel->open(link.buffer)) {
            if (opened.failed) {
                toEditor({{"closed", "The session key did not match."}});
                link.socket->disconnectFromHost();
                return;
            }
            toEditor({{"msg", QJsonDocument::fromJson(opened.plaintext).object()}});
        }
    }

    QJsonObject config_;
    QByteArray secret_;
    QTcpServer server_;
    QHash<int, std::shared_ptr<Link>> links_;
    std::shared_ptr<Link> guest_;
    int nextId_ = 1;
};

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    std::string first;
    if (!std::getline(std::cin, first)) {
        return 1;
    }
    Share share(QJsonDocument::fromJson(QByteArray::fromStdString(first)).object());
    if (!share.start()) {
        toEditor({{"error", "start"}});
        return 1;
    }
    std::thread([&share] {
        std::string line;
        while (std::getline(std::cin, line)) {
            QMetaObject::invokeMethod(&share, [&share, data = QByteArray::fromStdString(line)] { share.fromEditor(data); },
                                      Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(&share, [&share] { share.shutdown(); }, Qt::QueuedConnection);
    }).detach();
    return app.exec();
}
