#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>

namespace mcp_fixture {

inline const QByteArray kToken(64, 'a');

inline QByteArray post(const QJsonObject& body, const QByteArray& token = kToken, const QByteArray& extra = {}) {
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer " + token + "\r\nContent-Type: application/json\r\n"
           + extra + "Content-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json;
}

// 送一個 HTTP 請求並讀到連線關閉 / Send one HTTP request and read until the connection closes.
inline QByteArray exchange(quint16 port, const QByteArray& raw) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(5000)) {
        return {};
    }
    socket.write(raw);
    QByteArray response;
    while (socket.state() == QAbstractSocket::ConnectedState && socket.waitForReadyRead(10000)) {
        response += socket.readAll();
    }
    return response + socket.readAll();
}

inline QJsonObject jsonBody(const QByteArray& response) {
    return QJsonDocument::fromJson(response.mid(response.indexOf("\r\n\r\n") + 4)).object();
}

}  // namespace mcp_fixture
