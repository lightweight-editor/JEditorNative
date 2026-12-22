#include "core/BrowserAddress.h"

#include <QRegularExpression>
#include <QStringList>

namespace je {

namespace {

const QStringList& allowedSchemes() {
    static const QStringList schemes{QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("file"),
                                     QStringLiteral("about")};
    return schemes;
}

// 打了 scheme 的網址（https://…、about:blank）照原樣開，但只限允許的 scheme
// An address typed with its scheme (https://…, about:blank) opens as is, but only for the allowed schemes.
QUrl explicitAddress(const QString& text) {
    if (!text.contains(QLatin1String("://")) && !text.startsWith(QLatin1String("about:"), Qt::CaseInsensitive)) {
        return {};
    }
    const QUrl url(text, QUrl::StrictMode);
    return url.isValid() && allowedSchemes().contains(url.scheme().toLower()) ? url : QUrl();
}

// 主機名稱（去掉路徑與連接埠）：localhost、IP 或帶點的網域
// The host name (path and port removed): localhost, an IP address or a dotted domain.
QString hostOf(const QString& text) {
    QString host = text.section(u'/', 0, 0);
    const qsizetype colon = host.lastIndexOf(u':');
    if (colon > 0 && !host.mid(colon + 1).isEmpty()) {
        bool isPort = false;
        host.mid(colon + 1).toUInt(&isPort);
        host = isPort ? host.left(colon) : QString();
    }
    return host;
}

// QtCore 沒有 QHostAddress（在 QtNetwork），所以用樣式比對 IPv4 與方括號裡的 IPv6
// QtCore has no QHostAddress (it lives in QtNetwork), so IPv4 and bracketed IPv6 are matched by pattern.
bool isLocal(const QString& host) {
    static const QRegularExpression ipv4(QStringLiteral(R"(^\d{1,3}(\.\d{1,3}){3}$)"));
    return host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0 || ipv4.match(host).hasMatch() ||
           (host.startsWith(u'[') && host.endsWith(u']'));
}

bool looksLikeDomain(const QString& host) {
    static const QRegularExpression domain(QStringLiteral(R"(^[\w-]+(\.[\w-]+)+$)"),
                                           QRegularExpression::UseUnicodePropertiesOption);
    return domain.match(host).hasMatch();
}

}  // namespace

QUrl browserTarget(const QString& typed, const QString& searchPrefix) {
    const QString text = typed.trimmed();
    if (text.isEmpty()) {
        return {};
    }
    static const QRegularExpression space(QStringLiteral(R"(\s)"));
    if (!text.contains(space)) {
        if (const QUrl url = explicitAddress(text); url.isValid()) {
            return url;
        }
        const QString host = hostOf(text);
        // 本機的開發伺服器多半沒有 TLS，其他網域預設走 https
        // Local development servers rarely have TLS; other domains default to https.
        if (!host.isEmpty() && isLocal(host)) {
            return QUrl(QStringLiteral("http://") + text);
        }
        if (looksLikeDomain(host)) {
            return QUrl(QStringLiteral("https://") + text);
        }
    }
    return QUrl(searchPrefix + QString::fromLatin1(QUrl::toPercentEncoding(text)));
}

}  // namespace je
