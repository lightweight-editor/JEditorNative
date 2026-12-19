// JEditorMedia：播放音訊與影片（MP3、WAV、FLAC、MP4…）的獨立程式。只有它連結 Qt Multimedia，編輯器本身不載入；
// 第一次開啟媒體檔時才啟動。與編輯器之間是 stdin 的 JSON 行（{"open": 路徑}）。
// JEditorMedia: a separate program that plays audio and video (MP3, WAV, FLAC, MP4…). Only it links Qt Multimedia;
// the editor itself never loads it, and it starts the first time a media file is opened. The editor sends JSON lines
// ({"open": path}) on stdin.
#include <QApplication>
#include <QAudioOutput>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QScreen>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoWidget>
#include <QWidget>

#include <algorithm>
#include <iostream>
#include <string>
#include <thread>

namespace {

// 視窗尺寸以 16 像素行高設計，依介面字型換算，改字型或縮放時跟著變大變小（同 ui/UiMetrics.h，輔助程式不連結 ui）
// Window sizes are designed for a 16-pixel line height and converted with the UI font, so they follow the font and
// scale (as ui/UiMetrics.h does; the helper does not link the ui library).
constexpr int kDesignLineHeight = 16;
constexpr int kVideoWidth = 960;
constexpr int kVideoHeight = 600;
constexpr int kAudioWidth = 520;
constexpr int kVolumeWidth = 100;
constexpr int kVolumeSteps = 100;
constexpr qint64 kMsPerSecond = 1000;
constexpr qint64 kSecondsPerMinute = 60;

int scaled(int designPixels) {
    const int line = QFontMetrics(QApplication::font()).height();
    return std::max(1, designPixels * line / kDesignLineHeight);
}

QString clock(qint64 ms) {
    const qint64 seconds = ms / kMsPerSecond;
    return QStringLiteral("%1:%2").arg(seconds / kSecondsPerMinute).arg(seconds % kSecondsPerMinute, 2, 10, QLatin1Char('0'));
}

bool videoFile(const QString& path) {
    static const QStringList video{"mp4", "m4v", "mov", "mkv", "webm", "avi", "wmv"};
    return video.contains(QFileInfo(path).suffix().toLower());
}

/// 一個檔案一個播放視窗 / One player window per file.
class Player final : public QWidget {
public:
    explicit Player(const QString& path) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QFileInfo(path).fileName());
        player_.setAudioOutput(&audio_);
        auto* layout = new QVBoxLayout(this);
        if (videoFile(path)) {
            auto* video = new QVideoWidget(this);
            player_.setVideoOutput(video);
            layout->addWidget(video, 1);
            // 大字型或小螢幕時不超出可用的螢幕範圍 / With a large font or a small screen, stay within the available area.
            resize(QSize(scaled(kVideoWidth), scaled(kVideoHeight)).boundedTo(screen()->availableSize()));
        } else {
            layout->addWidget(new QLabel(QFileInfo(path).fileName(), this));
            resize(scaled(kAudioWidth), sizeHint().height());
        }
        layout->addLayout(controls());
        player_.setSource(QUrl::fromLocalFile(path));
        connect(&player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString& message) {
            time_->setText(message);
        });
        player_.play();
    }

private:
    QHBoxLayout* controls() {
        auto* row = new QHBoxLayout;
        auto* play = new QToolButton(this);
        play->setIcon(style()->standardIcon(QStyle::SP_MediaPause));
        auto* position = new QSlider(Qt::Horizontal, this);
        time_ = new QLabel(clock(0), this);
        auto* mute = new QToolButton(this);
        mute->setCheckable(true);
        mute->setIcon(style()->standardIcon(QStyle::SP_MediaVolume));
        auto* volume = new QSlider(Qt::Horizontal, this);
        volume->setRange(0, kVolumeSteps);
        volume->setValue(kVolumeSteps);
        volume->setMaximumWidth(scaled(kVolumeWidth));
        row->addWidget(play);
        row->addWidget(position, 1);
        row->addWidget(time_);
        row->addWidget(mute);
        row->addWidget(volume);
        connect(play, &QToolButton::clicked, this, [this] {
            player_.playbackState() == QMediaPlayer::PlayingState ? player_.pause() : player_.play();
        });
        connect(&player_, &QMediaPlayer::playbackStateChanged, this, [this, play](QMediaPlayer::PlaybackState state) {
            play->setIcon(style()->standardIcon(state == QMediaPlayer::PlayingState ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
        });
        connect(&player_, &QMediaPlayer::durationChanged, position, [position](qint64 ms) { position->setRange(0, static_cast<int>(ms)); });
        connect(&player_, &QMediaPlayer::positionChanged, this, [this, position](qint64 ms) {
            if (!position->isSliderDown()) {
                position->setValue(static_cast<int>(ms));
            }
            time_->setText(clock(ms) + QStringLiteral(" / ") + clock(player_.duration()));
        });
        connect(position, &QSlider::sliderMoved, this, [this](int ms) { player_.setPosition(ms); });
        connect(mute, &QToolButton::toggled, &audio_, &QAudioOutput::setMuted);
        connect(volume, &QSlider::valueChanged, this, [this](int value) { audio_.setVolume(static_cast<float>(value) / kVolumeSteps); });
        return row;
    }

    QMediaPlayer player_;
    QAudioOutput audio_;
    QLabel* time_ = nullptr;
};

void open(const QString& path) {
    if (QFileInfo(path).isFile()) {
        auto* player = new Player(path);
        player->show();
        player->raise();
        player->activateWindow();
    }
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    for (const QString& path : QApplication::arguments().mid(1)) {
        open(path);
    }
    // 編輯器關閉輸入（編輯器結束）時，播放器也跟著結束 / When the editor closes our input (it exited), the player exits too.
    std::thread([&app] {
        std::string line;
        while (std::getline(std::cin, line)) {
            const QString path = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object().value("open").toString();
            QMetaObject::invokeMethod(&app, [path] { open(path); }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(&app, &QCoreApplication::quit, Qt::QueuedConnection);
    }).detach();
    return QApplication::exec();
}
