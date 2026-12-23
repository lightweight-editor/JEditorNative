#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QProcessEnvironment>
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

/// 容器引擎：自動（有 docker 用 docker，否則 podman）、Docker 或 Podman。
/// The container engine: automatic (docker when found, otherwise podman), Docker or Podman.
enum class ContainerEngine { Automatic, Docker, Podman };
/// 設定裡存的引擎選擇 / The engine choice in the settings.
inline constexpr char kContainerEngineKey[] = "docker/engine";
/// "auto"、"docker" 或 "podman" / "auto", "docker" or "podman".
QString containerEngineKey(ContainerEngine engine);
/// 不認得的值當成自動 / An unknown value means automatic.
ContainerEngine containerEngineFromKey(const QString& key);
/// 要在 PATH 找的程式，依序 / The programs to look for on PATH, in order.
QStringList containerEnginePrograms(ContainerEngine choice);
/// 找到的程式（解析後的實際路徑）是 podman 就用 Podman 的格式，否則用 Docker 的。
/// Podman's formats when the program found (after resolving links) is podman, otherwise Docker's.
ContainerEngine containerEngineForProgram(const QString& program);
/// 命令列程式名稱，自動視為 docker / The command-line program name; automatic counts as docker.
QString containerEngineName(ContainerEngine engine);
/// 訊息裡用的名稱（Docker 或 Podman），自動視為 Docker / The name used in messages, Docker or Podman; automatic counts as Docker.
QString containerEngineDisplayName(ContainerEngine engine);

/// 本機的環境，去掉 Docker 與 Podman 的遠端連線變數，所以只碰得到本機的容器。
/// This computer's environment without Docker's and Podman's remote-connection variables, so that only local containers
/// are reached.
QProcessEnvironment localContainerEnvironment();
/// 每個指令開頭的參數：Docker 固定用本機的 default context；Podman 沒有 context。
/// What every command starts with: Docker always uses the local default context; Podman has no contexts.
QStringList containerBaseArguments(ContainerEngine engine);
/// Docker、Podman、Compose 或作業系統會從用戶端的環境讀的變數（PATH、HOME 等）/ A variable that Docker, Podman, Compose or
/// the system reads from the client's environment, such as PATH and HOME.
bool containerClientVariable(const QString& name);
/// 把變數交給容器：值放進用戶端的 environment，參數只有「option 名稱」，所以密碼不會出現在命令列。用戶端自己要用的
/// 名稱（PATH、HOME 等）只能寫成「名稱=值」。option 空白時只回傳名稱清單。
/// Hand variables to a container: values go into the client's environment and the arguments hold "option NAME" only, so a
/// password never shows in a command line. Names the client itself needs (PATH, HOME and so on) have to be written as
/// NAME=value. An empty option returns the bare names.
QStringList passContainerVariables(const QString& option, const QMap<QString, QString>& variables, QProcessEnvironment& environment);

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

/// docker ps -a 每行一個 JSON 物件；podman ps -a 輸出一個 JSON 陣列。
/// docker ps -a prints one JSON object per line; podman ps -a prints one JSON array.
QStringList dockerListArguments(ContainerEngine engine = ContainerEngine::Docker);
/// 兩種輸出（每行一個物件或一個陣列）與兩種欄位名稱都接受；任何一筆不是預期格式就整份拒絕，不顯示猜出來的內容。
/// Accepts both shapes (an object per line or one array) and both engines' field names. A single
/// unexpected entry rejects the whole output rather than showing a guess.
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

QStringList dockerImageListArguments(ContainerEngine engine = ContainerEngine::Docker);
/// Podman 的映像一筆可有多個標籤，每個標籤一列，和 docker images 一樣；ID 一律補成 "sha256:…"。
/// A Podman image may carry several tags; each becomes a row, as docker images does. IDs always
/// become "sha256:…".
std::optional<QList<DockerImage>> parseDockerImages(const QByteArray& output);
/// 映像 ID 是 "sha256:" 加 64 個十六進位字元 / An image ID is "sha256:" followed by 64 hexadecimal characters.
bool validDockerImageId(const QString& id);
/// Podman 收不加前綴的完整 ID / Podman gets the full ID without the prefix.
QStringList dockerRemoveImageArguments(const QString& id, ContainerEngine engine = ContainerEngine::Docker);

QStringList dockerVolumeListArguments(ContainerEngine engine = ContainerEngine::Docker);
std::optional<QList<DockerResource>> parseDockerVolumes(const QByteArray& output);
/// 磁碟區名稱以英數開頭，只含英數、底線、點與連字號 / A volume name starts alphanumeric and holds letters, digits, _ . and -.
bool validDockerVolume(const QString& name);
QStringList dockerRemoveVolumeArguments(const QString& name);

QStringList dockerNetworkListArguments(ContainerEngine engine = ContainerEngine::Docker);
/// 沒有 ID 的網路（舊版 Podman）照樣列出，ID 留空、不能移除。
/// A network without an ID (older Podman) is still listed, with an empty ID, and cannot be removed.
std::optional<QList<DockerResource>> parseDockerNetworks(const QByteArray& output);
/// Docker 內建的 bridge、host 與 none 網路不能移除；Podman 另有預設的 podman 網路。
/// Docker's built-in bridge, host and none networks cannot be removed; Podman adds its default podman network.
bool builtInDockerNetwork(const QString& name, ContainerEngine engine = ContainerEngine::Docker);
QStringList dockerRemoveNetworkArguments(const QString& id);

}  // namespace je
