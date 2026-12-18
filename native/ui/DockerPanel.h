#pragma once

#include "core/DockerContainers.h"

#include <QPointer>
#include <QWidget>

#include <functional>

class QLabel;
class QPlainTextEdit;
class QProcess;
class QToolButton;
class QTreeWidget;

namespace je {

/// Services 的 Docker 分頁：列出容器、啟動、停止、重新啟動與看記錄。全部透過非同步的 docker CLI 程序，
/// 有逾時與輸出上限；一次只執行一個動作。
/// The Docker page of Services: lists containers and starts, stops, restarts or shows their logs. Everything
/// goes through asynchronous docker CLI processes with timeouts and output limits, one action at a time.
class DockerPanel final : public QWidget {
    Q_OBJECT

public:
    /// command 空白時在 PATH 找 docker（略過專案內的同名程式）；測試可給替身程式與前置參數。
    /// An empty command finds docker on PATH, skipping same-named programs inside the project. Tests may
    /// pass a stand-in program with leading arguments.
    explicit DockerPanel(const QString& project, QStringList command = {}, QWidget* parent = nullptr);
    ~DockerPanel() override;

    void refresh();

signals:
    void message(const QString& text);

protected:
    void showEvent(QShowEvent* event) override;

private:
    using Done = std::function<void(bool ok, const QByteArray& output)>;
    void withCommand(std::function<void()> next);
    void runDocker(const QStringList& arguments, qsizetype limit, int timeoutMs, Done done);
    void act(DockerAction action);
    void display(const QList<DockerContainer>& containers);
    void updateButtons();

    QString project_;
    QStringList command_;
    QTreeWidget* list_;
    QPlainTextEdit* logs_;
    QLabel* summary_;
    QToolButton* start_;
    QToolButton* stop_;
    QToolButton* restart_;
    QToolButton* logsButton_;
    QPointer<QProcess> process_;
    bool resolving_ = false;
    bool loaded_ = false;
};

}  // namespace je
