#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

inline constexpr int kMaxDockerContainers = 2000;
/// docker ps 與 docker logs 輸出的上限；超過就停止讀取並終止程序。
/// The output limits of docker ps and docker logs; past them reading stops and the process is killed.
inline constexpr qsizetype kMaxDockerListBytes = 4 * 1024 * 1024;
inline constexpr qsizetype kMaxDockerLogBytes = 1024 * 1024;
inline constexpr int kDockerLogLines = 500;

struct DockerContainer {
    QString id;
    QString name;
    QString image;
    /// running、exited、paused、created、restarting、removing 或 dead / One of Docker's container states.
    QString state;
    QString status;
    QString ports;
    bool running() const { return state == QLatin1String("running") || state == QLatin1String("restarting"); }
};

enum class DockerAction { Start, Stop, Restart, Logs };

/// docker ps -a 每行一個 JSON 物件 / docker ps -a with one JSON object per line.
QStringList dockerListArguments();
/// 任何一行不是預期格式就整份拒絕，不顯示猜出來的內容。
/// A single unexpected line rejects the whole output rather than showing a guess.
std::optional<QList<DockerContainer>> parseDockerContainers(const QByteArray& output);

/// 容器 ID 只能是 12–64 個小寫十六進位字元，所以不會被當成選項。
/// A container ID is 12 to 64 lower-case hexadecimal characters, so it can never pass as an option.
bool validDockerId(const QString& id);
/// ID 無效時回傳空清單 / Empty when the ID is invalid.
QStringList dockerActionArguments(DockerAction action, const QString& id);

}  // namespace je
