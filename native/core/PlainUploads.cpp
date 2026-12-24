#include "core/PlainUploads.h"

#include "core/ClientProcess.h"
#include "core/RemoteJobs.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>

namespace je {

namespace {

constexpr int kConnectSeconds = 10;
constexpr int kTransferSeconds = 120;
// 讓 curl 自己先逾時，才有明確的訊息 / curl times out first, which gives a clear message.
constexpr int kGraceMs = 5000;
constexpr qsizetype kMaxOutputBytes = 256 * 1024;
constexpr qsizetype kMaxDetailChars = 300;
// 傳送的是暫存副本：名稱固定，sftp 才不會把檔名裡的 [ ] 當成萬用字元；內容也不會在途中改變。
// What is sent is a temporary copy. Its fixed name keeps sftp from reading [ ] in a file name as a pattern, and its
// content cannot change on the way.
constexpr char kLocalName[] = "upload.bin";
// 這個連接埠一開始就加密，其他的連上後才要求加密 / This port is encrypted from the start; others ask for it after connecting.
constexpr int kImplicitFtpsPort = 990;
constexpr int kSshFailed = 255;
constexpr int kCurlNoSuchHost = 6;
constexpr int kCurlNoConnection = 7;
constexpr int kCurlAccessDenied = 9;
constexpr int kCurlQuoteFailed = 21;
constexpr int kCurlTlsFailed = 35;
constexpr int kCurlUntrusted = 60;
constexpr int kCurlNoEncryption = 64;
constexpr int kCurlLoginDenied = 67;

QString tr(const char* text) {
    return QCoreApplication::translate("PlainUploads", text);
}

// 遠端可以決定這段文字，所以只留一行可列印字元。sftp 把原因寫在最後一行，curl 寫在第一行，後面是一般說明。
// The host controls this text, so keep one line of printable characters. sftp gives the reason in its last line and curl
// in its first, before general advice.
QString withDetail(const QString& message, const QByteArray& errors, int lineNumber) {
    QString detail;
    for (const QChar c : QString::fromUtf8(errors).trimmed().section(u'\n', lineNumber, lineNumber)) {
        if (c.isPrint() && detail.size() < kMaxDetailChars) {
            detail.append(c);
        }
    }
    return detail.trimmed().isEmpty() ? message : message + u' ' + detail.trimmed();
}

PlainUploadResult sftpFailure(const ClientReply& reply) {
    const bool connection = reply.code == kSshFailed;
    return {withDetail(connection ? tr("SFTP could not connect. Check the saved host key and key authentication.")
                                  : tr("The SFTP server refused the upload."),
                       reply.errors, -1),
            connection};
}

PlainUploadResult ftpFailure(const ClientReply& reply) {
    switch (reply.code) {
    case kCurlLoginDenied: return {tr("The FTP server refused the user name or password."), true};
    case kCurlUntrusted: return {tr("This computer does not trust the FTPS server's certificate, so the password was not sent."), true};
    case kCurlNoEncryption: return {tr("This server offers no FTPS, so the password was not sent."), true};
    case kCurlQuoteFailed: return {tr("Check the remote project folder and its permissions."), true};
    case kCurlAccessDenied: return {tr("Check the remote project folder and its permissions."), false};
    default:
        return {withDetail(tr("The FTP upload failed."), reply.errors, 0),
                reply.code == kCurlNoSuchHost || reply.code == kCurlNoConnection || reply.code == kCurlTlsFailed};
    }
}

QString encodedPath(const QString& path) {
    return QString::fromLatin1(QUrl::toPercentEncoding(path, "/"));
}

}  // namespace

QByteArray sftpBatch(const RemoteHost& host, const QString& path) {
    // 路徑已檢查過，不含引號、反斜線與控制字元 / Paths were checked: no quotes, backslashes or control characters.
    QString batch = QStringLiteral("cd \"%1\"\n").arg(host.root);
    for (qsizetype slash = path.indexOf(u'/'); slash >= 0; slash = path.indexOf(u'/', slash + 1)) {
        // 前面的 - 表示已經存在也繼續 / The leading - carries on when the folder exists.
        batch += QStringLiteral("-mkdir \"%1\"\n").arg(path.left(slash));
    }
    if (!path.isEmpty()) {
        batch += QStringLiteral("put %1 \"%2\"\n").arg(QLatin1StringView(kLocalName), path);
    }
    return batch.toUtf8();
}

QStringList sftpArguments(const RemoteHost& host, const QString& ssh) {
    return QStringList{"-S", ssh} + strictSshOptions()
           + QStringList{"-o", "ClearAllForwardings=yes", "-P", QString::number(host.port), "-b", "-", "--", host.address};
}

QStringList ftpArguments(const RemoteHost& host, const QString& path) {
    const bool implicit = host.kind == RemoteHost::Kind::Ftps && host.port == kImplicitFtpsPort;
    const QString scheme = implicit ? QStringLiteral("ftps") : QStringLiteral("ftp");
    // 開頭的 %2F 是伺服器的根目錄，不是登入後的資料夾 / The leading %2F is the server's root, not the login folder.
    const QString target = path.isEmpty() ? QString() : QStringLiteral("%2F") + encodedPath(host.root.mid(1) + u'/' + path);
    QStringList arguments{"--disable", "--silent", "--show-error", "--config", "-", "--proto", u'=' + scheme,
                          "--connect-timeout", QString::number(kConnectSeconds), "--max-time", QString::number(kTransferSeconds),
                          "--quote", QStringLiteral("CWD ") + host.root};
    if (host.kind == RemoteHost::Kind::Ftps) {
        arguments << "--ssl-reqd";
    }
    if (path.isEmpty()) {
        arguments << "--head";
    } else {
        arguments << "--ftp-create-dirs" << "--upload-file" << kLocalName;
    }
    return arguments << "--url"
                     << QStringLiteral("%1://%2:%3/").arg(scheme, host.address.section(u'@', 1), QString::number(host.port)) + target;
}

QByteArray curlLogin(const RemoteHost& host, const QString& password) {
    if (password.contains(u'\n') || password.contains(u'\r') || password.contains(QChar::Null)) {
        return {};
    }
    QString quoted = password;
    quoted.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\""));
    return QStringLiteral("user = \"%1:%2\"\n").arg(host.address.section(u'@', 0, 0), quoted).toUtf8();
}

PlainUploadResult runPlainUpload(const PlainUpload& upload, const std::function<bool()>& canceled) {
    const RemoteHost& host = upload.host;
    const bool sftp = host.kind == RemoteHost::Kind::Sftp;
    RunCommand command;
    command.environment = QProcessEnvironment::systemEnvironment();
    QByteArray input;
    if (sftp) {
        const QString ssh = trustedClient(QStringLiteral("ssh"), command.environment, host.project);
        command.program = ssh.isEmpty() ? QString() : trustedClient(QStringLiteral("sftp"), command.environment, host.project);
        command.arguments = sftpArguments(host, ssh);
        command.environment.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("never"));
        input = sftpBatch(host, upload.path);
    } else {
        command.program = findSystemCurl(host.project);
        command.arguments = ftpArguments(host, upload.path);
        input = curlLogin(host, upload.password);
    }
    if (command.program.isEmpty()) {
        return {sftp ? tr("Install the OpenSSH client, including sftp, on PATH outside the project.") : tr("curl was not found."), true};
    }
    if (input.isEmpty()) {
        return {tr("The password cannot contain a line break."), true};
    }
    const QTemporaryDir folder;
    QFile copy(folder.filePath(QLatin1StringView(kLocalName)));
    if (!folder.isValid() || !copy.open(QIODevice::WriteOnly) || copy.write(upload.bytes) != upload.bytes.size() || !copy.flush()) {
        return {tr("The file could not be prepared for the upload.")};
    }
    copy.close();
    command.workingDirectory = folder.path();
    const ClientReply reply = runClient(command, input, {kMaxOutputBytes, kTransferSeconds * 1000 + kGraceMs}, canceled);
    if (reply.end == ClientReply::End::Stopped) {
        return {tr("The upload timed out or was canceled.")};
    }
    if (reply.end == ClientReply::End::Exited && reply.code == 0) {
        return {};
    }
    return sftp ? sftpFailure(reply) : ftpFailure(reply);
}

}  // namespace je
