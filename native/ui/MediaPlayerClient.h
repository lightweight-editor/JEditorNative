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
    /// 播放器不在或先前啟動失敗時回傳假 / False when the player is not installed or failed to start before.
    bool open(const QString& path);
    bool running() const;

signals:
    /// 播放器啟動後馬上異常結束，path 沒有開成 / The player ended abnormally right after starting, so path did not open.
    void failed(const QString& path);

private:
    HelperProcess* helper_;
    QString last_;
    bool broken_ = false;
};

}  // namespace je
