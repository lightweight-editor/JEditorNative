#include "ui/MediaPlayerClient.h"

#include "ui/HelperProcess.h"
#include "ui/McpBridge.h"

#include <QFileInfo>
#include <QJsonObject>

namespace je {

MediaPlayerClient::MediaPlayerClient(QObject* parent, QString program)
    : QObject(parent), helper_(new HelperProcess(program.isEmpty() ? helperPath() : std::move(program), this)) {
    connect(helper_, &HelperProcess::failed, this, [this] {
        broken_ = true;
        emit failed(last_);
    });
}

QString MediaPlayerClient::helperPath() {
    return McpBridge::helperPath(QStringLiteral("media/JEditorMedia.exe"));
}

bool MediaPlayerClient::isMediaFile(const QString& path) {
    static const QStringList extensions{"mp3", "wav", "flac", "ogg", "oga", "opus", "m4a", "aac", "wma", "mp4", "m4v", "mov", "mkv", "webm", "avi", "wmv"};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}

bool MediaPlayerClient::open(const QString& path) {
    if (broken_) {
        return false;
    }
    last_ = path;
    // 播放器不在時呼叫端改用系統預設的程式 / Without the player the caller falls back to the system's default program.
    return helper_->send({QJsonObject{{"open", QFileInfo(path).absoluteFilePath()}}});
}

bool MediaPlayerClient::running() const {
    return helper_->running();
}

}  // namespace je
