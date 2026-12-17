#pragma once

#include <QString>
#include <QUrl>

namespace je {

/// PyCharm 的 External Documentation（Shift+F1）：由定義所在的檔案判斷是標準函式庫還是第三方套件，
/// 標準函式庫開 docs.python.org 的對應段落，第三方套件開 PyPI 的專案頁。認不出來時回傳空網址。
/// PyCharm's External Documentation (Shift+F1): the file a definition lives in tells the standard
/// library from third-party packages; the standard library opens the matching docs.python.org
/// section, a third-party package its PyPI page. An empty URL when neither can be told.
QUrl externalDocumentationUrl(const QString& definitionPath, const QString& name);

/// 找不到定義時：用 docs.python.org 的搜尋 / Without a definition: the docs.python.org search.
QUrl pythonDocsSearchUrl(const QString& word);

}  // namespace je
