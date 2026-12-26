#pragma once

#include "core/PageElement.h"

#include <QJsonObject>
#include <QObject>
#include <QUrl>

namespace je {

class HelperProcess;

/// 啟動並對話 JEditorBrowser（有分頁的網頁瀏覽器）。編輯器自己不載入 Qt WebEngine，瀏覽器視窗關掉後輔助程式就結束，
/// 所以它只在開著的時候佔記憶體。介面文字由編輯器翻譯後在啟動時送過去，輔助程式不需要翻譯表。
/// Starts and talks to JEditorBrowser, the tabbed web browser. The editor itself never loads Qt WebEngine, and the
/// helper ends when its window closes, so it uses memory only while it is open. The editor translates the interface
/// text and sends it at start, so the helper needs no translation tables.
class BrowserClient final : public QObject {
    Q_OBJECT

public:
    explicit BrowserClient(QObject* parent = nullptr, QString program = {});

    static QString helperPath();
    /// 在新分頁開啟網址，空網址開首頁。瀏覽器不在或先前啟動失敗時回傳假 / Opens the URL in a new tab; an empty URL opens
    /// the home page. False when the browser is not installed or failed to start before.
    bool open(const QUrl& url = {});
    bool running() const;
    /// 啟動時送出的設定：介面文字、首頁與搜尋網址 / The setup sent at start: interface text, home page and search URL.
    static QJsonObject setup();

signals:
    /// 使用者在網頁上點了一個元素並寫下意見 / The user clicked an element of a page and commented on it.
    void elementPicked(const je::PageElement& element);
    /// 瀏覽器啟動後馬上異常結束，url 沒有開成 / The browser ended abnormally right after starting, so url did not open.
    void failed(const QUrl& url);

private:
    HelperProcess* helper_;
    QUrl last_;
    bool broken_ = false;
};

}  // namespace je
