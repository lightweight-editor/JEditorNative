#include "ui/BrowserClient.h"

#include "core/BrowserAddress.h"
#include "ui/HelperProcess.h"
#include "ui/McpBridge.h"

#include <QCoreApplication>

namespace je {

BrowserClient::BrowserClient(QObject* parent, QString program)
    : QObject(parent), helper_(new HelperProcess(program.isEmpty() ? helperPath() : std::move(program), this)) {
    connect(helper_, &HelperProcess::failed, this, [this] {
        broken_ = true;
        emit failed(last_);
    });
    connect(helper_, &HelperProcess::received, this, [this](const QJsonObject& message) {
        if (const auto element = readPageElement(message.value(QLatin1String("element")).toObject())) {
            emit elementPicked(*element);
        }
    });
}

QString BrowserClient::helperPath() {
    // 和 JEditorWidgets 放在同一個資料夾，共用 WebEngine 的檔案 / Beside JEditorWidgets, sharing WebEngine's files.
    return McpBridge::helperPath(QStringLiteral("webview/JEditorBrowser.exe"));
}

bool BrowserClient::open(const QUrl& url) {
    if (broken_) {
        return false;
    }
    last_ = url;
    QList<QJsonObject> commands;
    if (!helper_->running()) {
        commands.append(QJsonObject{{"setup", setup()}});
    }
    commands.append(QJsonObject{{"open", url.toString()}});
    return helper_->send(commands);
}

bool BrowserClient::running() const {
    return helper_->running();
}

QJsonObject BrowserClient::setup() {
    const QJsonObject labels{
        {"title", tr("Web Browser")},
        {"back", tr("Back")},
        {"forward", tr("Forward")},
        {"reload", tr("Reload")},
        {"newTab", tr("New Tab")},
        {"address", tr("Search or enter an address")},
        {"find", tr("Find in page")},
        {"previous", tr("Previous Match")},
        {"next", tr("Next Match")},
        {"closeFind", tr("Close")},
        {"noMatches", tr("No matches")},
        {"matches", tr("%1 of %2")},
        {"saveDownload", tr("Save Download")},
        {"downloading", tr("Downloading %1…")},
        {"downloadingPercent", tr("Downloading %1 (%2%)")},
        {"downloaded", tr("Downloaded %1")},
        {"downloadFailed", tr("Download failed: %1")},
        {"downloadCancelled", tr("Download cancelled: %1")},
        {"pick", tr("Comment on an Element")},
        {"pickHint", tr("Click an element of the page. Esc cancels.")},
        {"pickComment", tr("What should change?")},
        {"pickSend", tr("Send to Agent")},
        {"pickCancel", tr("Cancel")},
    };
    // 瀏覽器在最前面時，只有它能讓編輯器的視窗到前面來 / While the browser is in front, only it can let the editor's window come forward.
    return {{"editor", QCoreApplication::applicationPid()},
            {"labels", labels},
            {"home", QString::fromLatin1(kBrowserHomePage)},
            {"search", QString::fromLatin1(kBrowserSearchPrefix)}};
}

}  // namespace je
