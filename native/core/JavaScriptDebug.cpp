#include "core/JavaScriptDebug.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

static void registerJavaScriptAdapter() {
    Q_INIT_RESOURCE(javascript);
}

namespace je {

bool isJavaScriptFile(const QString& path) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == "js" || suffix == "mjs" || suffix == "cjs";
}

bool isChromePageEndpoint(const QString& endpoint) {
    static const QRegularExpression pattern(
        QStringLiteral(R"(\Aws://127\.0\.0\.1:([1-9][0-9]{0,4})/devtools/page/[A-Za-z0-9_-]{1,128}\z)"));
    constexpr int kLastPort = 65535;
    const auto match = pattern.match(endpoint);
    return match.hasMatch() && match.capturedView(1).toInt() <= kLastPort;
}

QStringList javaScriptAdapterCommand() {
    registerJavaScriptAdapter();
    QFile script(QStringLiteral(":/debugger/JavaScriptAdapter.cjs"));
    if (!script.open(QIODevice::ReadOnly)) {
        return {};
    }
    // 命令列只有內嵌程式碼，分頁位址和使用者參數一律經由 DAP 管道傳送。
    // Only embedded code goes on the command line. Page endpoints and user arguments travel over DAP.
    return {"node", "--input-type=commonjs", "--eval", QString::fromUtf8(script.readAll())};
}

}  // namespace je
