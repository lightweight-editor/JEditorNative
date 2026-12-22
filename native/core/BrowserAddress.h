#pragma once

#include <QString>
#include <QUrl>

namespace je {

/// 瀏覽器開新分頁時的首頁與網址列搜尋用的網址前綴（和 JEDITOR 一樣用 Google）。
/// The browser's home page for a new tab and the URL prefix the address bar searches with (Google, as in JEDITOR).
inline constexpr char kBrowserHomePage[] = "https://www.google.com/";
inline constexpr char kBrowserSearchPrefix[] = "https://www.google.com/search?q=";

/// 把網址列打的文字變成要開的網址：像網址的就開，其餘交給搜尋引擎。空白文字回傳無效的網址。
/// 網址只接受 http、https、file 與 about，其他（例如 javascript:）當成搜尋字串，網址列不會變成執行程式碼的入口。
/// Turns what was typed in the address bar into the URL to open: what looks like an address opens, everything else
/// goes to the search engine. Blank text gives an invalid URL. Only http, https, file and about addresses are
/// accepted; anything else (javascript: for one) is searched for, so the address bar never runs code.
QUrl browserTarget(const QString& typed, const QString& searchPrefix = QString::fromLatin1(kBrowserSearchPrefix));

}  // namespace je
