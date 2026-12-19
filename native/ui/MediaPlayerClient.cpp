#include "ui/MediaPlayerClient.h"

#include "ui/McpBridge.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>

namespace je {

namespace {

constexpr int kStopTimeoutMs = 3000;

}  // namespace

MediaPlayerClient::MediaPlayerClient(QObject* parent, QString program) : QObject(parent), program_(std::move(program)) {}

MediaPlayerClient::~MediaPlayerClient() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    process->setParent(nullptr);
    if (process->state() == QProcess::NotRunning) {
        // 已經結束（或沒啟動）的不會再發 finished / A process that is not running emits no finished.
        process->deleteLater();
        return;
    }
    process->closeWriteChannel();
    QTimer::singleShot(kStopTimeoutMs, process, &QProcess::kill);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
}

QString MediaPlayerClient::helperPath() {
    return McpBridge::helperPath(QStringLiteral("media/JEditorMedia.exe"));
}

bool MediaPlayerClient::isMediaFile(const QString& path) {
    static const QStringList extensions{"mp3", "wav", "flac", "ogg", "oga", "opus", "m4a", "aac", "wma", "mp4", "m4v", "mov", "mkv", "webm", "avi", "wmv"};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}

bool MediaPlayerClient::open(const QString& path) {
    if (!process_) {
        const QString helper = program_.isEmpty() ? helperPath() : program_;
        if (helper.isEmpty()) {
            return false;
        }
        auto* process = new QProcess(this);
        process_ = process;
        process->setProgram(helper);
        process->setStandardOutputFile(QProcess::nullDevice());
        process->setStandardErrorFile(QProcess::nullDevice());
        // 播放器要真正的平台外掛，不沿用編輯器或測試的設定 / The player needs the real platform plugin.
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.remove(QStringLiteral("QT_QPA_PLATFORM"));
        process->setProcessEnvironment(environment);
        const auto discard = [this, process] {
            if (process_ == process) {
                process_ = nullptr;
            }
            process->deleteLater();
        };
        connect(process, &QProcess::finished, this, discard);
        // 啟動失敗不會有 finished：不丟掉它的話之後每次都寫進一個死掉的處理程序。
        // A start failure emits no finished; without this every later file would go to a dead process.
        connect(process, &QProcess::errorOccurred, this, [discard](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                discard();
            }
        });
        process->start();
        if (!process_) {
            // 呼叫端改用系統預設的程式 / The caller falls back to the system's default program.
            return false;
        }
    }
    process_->write(QJsonDocument(QJsonObject{{"open", QFileInfo(path).absoluteFilePath()}}).toJson(QJsonDocument::Compact) + '\n');
    return true;
}

}  // namespace je
