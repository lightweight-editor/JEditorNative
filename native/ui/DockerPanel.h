#pragma once

#include "core/DockerContainers.h"

#include <QPointer>
#include <QProcessEnvironment>
#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QTabWidget;
class QToolButton;
class QTreeWidget;

namespace je {

/// 一次執行一個 docker 程序：非同步、有逾時與輸出上限，結束時回報成功與否和輸出。
/// Runs one docker process at a time: asynchronous, with a timeout and an output limit, reporting
/// success and output when it ends.
class DockerRunner final : public QObject {
    Q_OBJECT

public:
    using Done = std::function<void(bool ok, const QByteArray& output)>;
    explicit DockerRunner(QObject* parent = nullptr);
    ~DockerRunner() override;
    bool busy() const { return process_ != nullptr; }
    /// 空白時用家目錄 / Empty means the home folder.
    void setWorkingDirectory(const QString& folder) { workingDirectory_ = folder; }
    /// 憑證等只給子程序的值 / Values only the child process sees, such as a credential.
    void setEnvironment(const QProcessEnvironment& environment) { environment_ = environment; }
    /// jsonOnly：只讀標準輸出（清單）；否則合併錯誤輸出，失敗時才看得到原因。
    /// jsonOnly reads standard output alone (lists). Otherwise errors are merged so a failure shows its reason.
    void run(const QStringList& command, const QStringList& arguments, qsizetype limit, int timeoutMs, bool jsonOnly,
             Done done);

signals:
    void busyChanged();

private:
    QPointer<QProcess> process_;
    QString workingDirectory_;
    QProcessEnvironment environment_ = QProcessEnvironment::systemEnvironment();
};

/// Services 的 Docker 分頁：容器（依 Compose 專案分組）與映像。可啟動、停止、重新啟動、看記錄與移除映像，
/// 全部透過 docker 或 podman CLI（工具列可選，存在設定裡）。
/// The Docker page of Services: containers, grouped by Compose project, and images. It starts, stops,
/// restarts, shows logs and removes images, all through the docker or podman CLI, chosen in the
/// toolbar and kept in the settings.
class DockerPanel final : public QWidget {
    Q_OBJECT

public:
    /// command 空白時依引擎選擇在 PATH 找 docker 或 podman（略過專案內的同名程式）；測試可給替身程式與前置參數，
    /// 這時選 Docker 或 Podman 只決定參數與輸出格式。
    /// An empty command finds docker or podman on PATH, as the engine choice says, skipping same-named
    /// programs inside the project. Tests may pass a stand-in program with leading arguments; the choice
    /// then only decides the arguments and output format.
    explicit DockerPanel(const QString& project, QStringList command = {}, QWidget* parent = nullptr);

    void refresh();

signals:
    void message(const QString& text);

protected:
    void showEvent(QShowEvent* event) override;

private:
    QWidget* createContainersPage();
    QWidget* createImagesPage();
    QComboBox* createEngineBox();
    void changeEngine();
    void resolved(const QString& program, std::function<void()> next);
    void withCommand(std::function<void()> next);
    QTreeWidget* resourceTree(const QString& name, const QStringList& headers);
    void loadImages();
    void loadVolumes();
    void loadNetworks();
    void act(DockerAction action);
    void removeSelected();
    void findCompose();
    void compose(bool up);
    void runCompose(bool up);
    void display(const QList<DockerContainer>& containers);
    void updateButtons();

    QString project_;
    QStringList command_;
    /// 建構時給的替身指令不會被引擎選擇換掉 / A command given at construction is never replaced by the engine choice.
    bool fixedCommand_;
    /// 實際使用的引擎（Docker 或 Podman），決定參數與輸出格式 / The engine in use, Docker or Podman: it decides arguments and formats.
    ContainerEngine engine_ = ContainerEngine::Docker;
    QComboBox* engineBox_ = nullptr;
    DockerRunner* runner_;
    QTabWidget* pages_;
    QTreeWidget* list_;
    QPlainTextEdit* logs_;
    QTreeWidget* images_;
    QTreeWidget* volumes_;
    QTreeWidget* networks_;
    QLabel* summary_;
    QToolButton* start_;
    QToolButton* stop_;
    QToolButton* restart_;
    QToolButton* logsButton_;
    QToolButton* remove_;
    QToolButton* composeUp_;
    QToolButton* composeDown_;
    QString composeFile_;
    bool composeSearched_ = false;
    QString containerSummary_;
    bool resolving_ = false;
    bool loaded_ = false;
};

}  // namespace je
