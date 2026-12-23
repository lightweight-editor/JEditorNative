#pragma once

#include "core/DockerContainers.h"
#include "core/RemoteHost.h"

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 編輯器用這個標籤找回自己建立的容器 / The label by which the editor finds the containers it created.
inline constexpr char kDevContainerLabel[] = "jeditor.devcontainer";
/// 建立當時的設定；和現在不同就表示要重建 / The configuration it was created from; a difference calls for a rebuild.
inline constexpr char kDevContainerFingerprint[] = "jeditor.fingerprint";

/// devcontainer.json（containers.dev 規格）裡編輯器用得到的部分，變數都已代入，路徑都是絕對路徑。
/// The parts of devcontainer.json (the containers.dev specification) that the editor uses, with variables substituted and
/// paths made absolute.
struct DevContainerConfig {
    QString error;
    QString project;
    QString file;
    QString id;
    QString fingerprint;
    QString name;
    /// 三選一：映像、Dockerfile 或 Compose / One of three: an image, a Dockerfile or Compose.
    QString image;
    QString dockerfile;
    QString context;
    QString target;
    QMap<QString, QString> buildArgs;
    QStringList buildOptions;
    QStringList composeFiles;
    QString service;
    QStringList runServices;
    QString workspaceFolder;
    QString workspaceMount;
    QStringList mounts;
    QMap<QString, QString> containerEnv;
    /// 還可能含有 ${containerEnv:…}，容器啟動後才知道值 / May still hold ${containerEnv:…}, known once the container runs.
    QMap<QString, QString> remoteEnv;
    QString containerUser;
    QString remoteUser;
    QStringList publish;
    QStringList runArgs;
    bool init = false;
    bool privileged = false;
    QStringList capAdd;
    QStringList securityOpt;
    bool overrideCommand = true;
    bool stopOnExit = true;
    /// 用了 Features：要靠官方的 devcontainer 指令 / Uses Features, which need the official devcontainer command.
    bool features = false;
    QStringList featureNames;
    QString python;
    QList<QStringList> createCommands;
    QList<QStringList> startCommands;
    QList<QStringList> attachCommands;
    /// initializeCommand：規格要在這台電腦上執行，所以編輯器只顯示 / initializeCommand: the specification runs it on this
    /// computer, so the editor only shows it.
    QString hostCommand;
    /// 檔案要求帶進容器的本機環境變數名稱 / The variables of this computer that the file asks to take along.
    QStringList localVariables;
    /// 它們的值，不能出現在顯示的輸出裡（路徑、使用者名稱等除外）/ Their values, kept out of displayed output, except paths,
    /// user names and the like.
    QStringList hiddenValues;
};

/// 專案裡的 devcontainer.json，依規格的順序。會讀檔案系統，請在工作執行緒呼叫。
/// The project's devcontainer.json files in the specification's order. Reads the file system, so call it on a worker.
QStringList findDevContainers(const QString& project);

/// 解析內容，不讀其他檔案；environment 供 ${localEnv:…} 查值 / Parse the content without reading other files;
/// environment answers ${localEnv:…}.
DevContainerConfig parseDevContainer(const QByteArray& json, const QString& project, const QString& file,
                                     const QProcessEnvironment& environment);
/// 讀檔並解析，請在工作執行緒呼叫 / Read and parse; call it on a worker.
DevContainerConfig readDevContainer(const QString& project, const QString& file, const QProcessEnvironment& environment);

/// 去掉註解與結尾逗號，其餘照舊 / Drop comments and trailing commas and keep the rest.
QByteArray strictJson(const QByteArray& jsonc);

/// 以下的變數值放進 environment，命令列只出現名稱 / Below, values go into environment; the command line shows names only.
QString devContainerImage(const DevContainerConfig& config);
QStringList devContainerBuildArguments(const DevContainerConfig& config, QProcessEnvironment& environment);
QStringList devContainerRunArguments(const DevContainerConfig& config, QProcessEnvironment& environment);
/// Compose 專案名稱 / The Compose project name.
QString devContainerComposeProject(const DevContainerConfig& config);
QStringList devContainerComposeArguments(const DevContainerConfig& config, const QString& overrideFile, bool build);
/// 加在使用者的 Compose 檔之後的設定（JSON 也是 YAML）/ Settings added after the user's Compose files; JSON is YAML too.
QByteArray devContainerComposeOverride(const DevContainerConfig& config, QProcessEnvironment& environment);
/// 官方 devcontainer 指令的 up，engine 是容器引擎的完整路徑 / "up" of the official devcontainer command; engine is the
/// container engine's full path.
QStringList devContainerCliArguments(const DevContainerConfig& config, const QString& engine);

/// 建立前給使用者確認的重點 / What the user confirms before anything is created.
QStringList devContainerSummary(const DevContainerConfig& config);

struct DevContainerState {
    QString id;
    bool running = false;
    QString fingerprint;
    QMap<QString, QString> environment;
    /// 映像的 devcontainer.metadata 標籤指定的使用者 / The user named by the image's devcontainer.metadata label.
    QString metadataUser;
    /// 在這台電腦上用同一個號碼連得到的埠 / Ports reachable on this computer under the same number.
    QList<int> ports;
};

QStringList devContainerListArguments(const DevContainerConfig& config);
/// docker ps -q 的輸出，略過不是 ID 的行 / The output of docker ps -q, skipping lines that are no ID.
QStringList parseContainerIds(const QByteArray& output);
/// docker inspect 一個容器的輸出 / The output of docker inspect for one container.
std::optional<DevContainerState> parseDevContainerState(const QByteArray& output);

/// 專案在容器裡的樣子：同一個資料夾，不必上傳 / The project as the container sees it: the same folder, so nothing is uploaded.
RemoteHost devContainerHost(const DevContainerConfig& config, const DevContainerState& state);

}  // namespace je
