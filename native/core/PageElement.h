#pragma once

#include <QJsonObject>
#include <QString>

#include <optional>

namespace je {

/// 使用者在網頁瀏覽器裡點的元素和寫的意見。除了意見，全部來自網頁，不可信
/// An element that the user clicked in the web browser, with their comment. All but the comment comes from the page and is not to be trusted.
struct PageElement {
    QString url;
    QString selector;
    QString text;
    QString html;
    QString styles;
    QString comment;
    int width = 0;
    int height = 0;
};

/// 沒有選擇器時沒有 / Nothing without a selector.
std::optional<PageElement> readPageElement(const QJsonObject& object);
/// 拿掉帳密；不是這台電腦或區域網路的網頁，也拿掉可能有權杖的查詢字串
/// Without a password, and without the query, which may hold a token, unless the page is on this computer or the local network.
QString pageAddress(const QString& url);
/// 交給代理的文字；使用者送出前會先看到 / The text for an agent, which the user sees before it is sent.
QString pageElementText(const PageElement& element);

}  // namespace je
