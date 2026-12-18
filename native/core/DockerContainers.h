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
    /// Compose 專案名稱（標籤 com.docker.compose.project），沒有時空白 / The Compose project label, empty when absent.
    QString compose;
    bool running() const { return state == QLatin1String("running") || state == QLatin1String("restarting"); }
};

enum class DockerAction { Start, Stop, Restart, Logs };

struct DockerImage {
    /// 完整 ID，例如 "sha256:…" / The full ID, such as "sha256:…".
    QString id;
    QString repository;
    QString tag;
    QString created;
    QString size;
};

/// 磁碟區或網路：名稱、驅動程式與範圍；網路另有 ID。
/// A volume or network: name, driver and scope. Networks also carry an ID.
struct DockerResource {
    QString id;
    QString name;
    QString driver;
    QString scope;
};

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

/// Compose 專案名稱只能是小寫英數、底線與連字號，且不以連字號開頭。
/// A Compose project name holds lower-case letters, digits, underscores and hyphens and never starts with a hyphen.
bool validComposeProject(const QString& project);
/// docker compose -p 專案 …；名稱無效時回傳空清單 / docker compose -p project …, empty for an invalid name.
QStringList dockerComposeArguments(DockerAction action, const QString& project);

/// 專案根目錄裡 Docker Compose 預設會找的檔案（compose.yaml 優先），沒有時空白；會讀檔案系統，請在工作執行緒呼叫。
/// The file Docker Compose looks for by default in the project root (compose.yaml first), or empty. It
/// touches the file system, so call it on a worker.
QString findComposeFile(const QString& projectRoot);
/// docker compose -f 檔案 up -d 或 down；檔案必須是絕對路徑的 .yml／.yaml。
/// docker compose -f file up -d, or down. The file must be an absolute .yml or .yaml path.
QStringList dockerComposeFileArguments(const QString& file, bool up);

QStringList dockerImageListArguments();
std::optional<QList<DockerImage>> parseDockerImages(const QByteArray& output);
/// 映像 ID 是 "sha256:" 加 64 個十六進位字元 / An image ID is "sha256:" followed by 64 hexadecimal characters.
bool validDockerImageId(const QString& id);
QStringList dockerRemoveImageArguments(const QString& id);

QStringList dockerVolumeListArguments();
std::optional<QList<DockerResource>> parseDockerVolumes(const QByteArray& output);
/// 磁碟區名稱以英數開頭，只含英數、底線、點與連字號 / A volume name starts alphanumeric and holds letters, digits, _ . and -.
bool validDockerVolume(const QString& name);
QStringList dockerRemoveVolumeArguments(const QString& name);

QStringList dockerNetworkListArguments();
std::optional<QList<DockerResource>> parseDockerNetworks(const QByteArray& output);
/// Docker 內建的 bridge、host 與 none 網路不能移除 / Docker's built-in bridge, host and none networks cannot be removed.
bool builtInDockerNetwork(const QString& name);
QStringList dockerRemoveNetworkArguments(const QString& id);

}  // namespace je
