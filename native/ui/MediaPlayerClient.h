#pragma once

#include <QObject>

namespace je {

class HelperProcess;

/// 啟動並對話 JEditorMedia（音訊與影片播放器）。編輯器自己不載入 Qt Multimedia。
/// Starts and talks to JEditorMedia, the audio and video player. The editor itself never loads Qt Multimedia.
class MediaPlayerClient final : public QObject {
    Q_OBJECT

public:
    explicit MediaPlayerClient(QObject* parent = nullptr, QString program = {});

    static QString helperPath();
    static bool isMediaFile(const QString& path);
    /// 播放器不在時回傳假 / False when the player is not installed.
    bool open(const QString& path);
    bool running() const;

private:
    HelperProcess* helper_;
};

}  // namespace je
