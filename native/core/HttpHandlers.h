#pragma once

#include "core/HttpRequests.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// .http 檔的回應處理腳本（"> {% … %}"）：從回應取值，存成給後面請求用的變數。不是 JavaScript 引擎，只認得固定的幾種寫法：
/// client.global.set("名稱", 值)、client.global.clear("名稱")、client.global.clearAll()。值可以是字串、數字、
/// response.status、response.body 加上 .名稱／[0]／["名稱"]、response.headers.valueOf("名稱")，以及字串開頭的相加。
/// client.test、client.log、client.assert 會略過。整段腳本先看完，有任何看不懂的敘述就一行都不執行，
/// 所以寫在 if 裡的設定不會被誤執行。
/// Response handler scripts ("> {% … %}") of .http files: take values from the response and keep them as variables for
/// later requests. This is no JavaScript engine; it knows a fixed set of forms: client.global.set("name", value),
/// client.global.clear("name") and client.global.clearAll(). A value is a string, a number, response.status,
/// response.body with .name / [0] / ["name"], response.headers.valueOf("name"), or a sum that starts with a string.
/// client.test, client.log and client.assert are skipped. The whole script is read first, and nothing in it runs when
/// any statement is not understood, so a value set inside an if is never set by mistake.
struct HttpHandlerChange {
    enum class Kind { Set, Clear, ClearAll };
    Kind kind = Kind::Set;
    QString name;
    QString value;
    bool operator==(const HttpHandlerChange&) const = default;
};

struct HttpHandlerResult {
    QList<HttpHandlerChange> changes;
    /// 給人看的說明；只提變數名稱，不含值，因為值常是憑證，而說明會存進回應紀錄。
    /// Notes for people. They name variables but never show values: values are often credentials and notes are stored
    /// in the response history.
    QStringList notes;
};

HttpHandlerResult runHttpHandler(const QString& script, const HttpResponseData& response);
void applyHttpHandlerChanges(const QList<HttpHandlerChange>& changes, QHash<QString, QString>* values);

}  // namespace je
