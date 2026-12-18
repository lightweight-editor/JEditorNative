#include "ui/DockerPanel.h"

#include "core/RemoteJobs.h"

#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <memory>

namespace je {

namespace {

constexpr int kListTimeoutMs = 30000;
// docker stop 預設等容器 10 秒再強制結束；留足時間 / docker stop waits 10 s before killing a container, so allow ample time.
constexpr int kActionTimeoutMs = 120000;
constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kRunningRole = Qt::UserRole + 2;
constexpr int kMaxLogBlocks = 5000;
constexpr qsizetype kMaxErrorChars = 300;
enum Column { kName, kImage, kState, kStatus, kPorts };

QString actionMessage(DockerAction action, bool ok, const QString& name, const QByteArray& output) {
    if (!ok) {
        return DockerPanel::tr("Docker could not change %1: %2")
            .arg(name, QString::fromUtf8(output).simplified().left(kMaxErrorChars));
    }
    switch (action) {
    case DockerAction::Start: return DockerPanel::tr("Started %1").arg(name);
    case DockerAction::Stop: return DockerPanel::tr("Stopped %1").arg(name);
    case DockerAction::Restart: return DockerPanel::tr("Restarted %1").arg(name);
    case DockerAction::Logs: break;
    }
    return {};
}

}  // namespace

DockerPanel::DockerPanel(const QString& project, QStringList command, QWidget* parent)
    : QWidget(parent), project_(project), command_(std::move(command)), list_(new QTreeWidget(this)),
      logs_(new QPlainTextEdit(this)), summary_(new QLabel(this)), start_(new QToolButton(this)), stop_(new QToolButton(this)),
      restart_(new QToolButton(this)), logsButton_(new QToolButton(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    auto* refreshButton = new QToolButton(this);
    refreshButton->setText(tr("Refresh"));
    start_->setText(tr("Start"));
    stop_->setText(tr("Stop"));
    restart_->setText(tr("Restart"));
    logsButton_->setText(tr("Logs"));
    for (auto* button : {refreshButton, start_, stop_, restart_, logsButton_}) {
        bar->addWidget(button);
    }
    bar->addWidget(summary_, 1);
    list_->setHeaderLabels({tr("Container"), tr("Image"), tr("State"), tr("Status"), tr("Ports")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    logs_->setReadOnly(true);
    logs_->setMaximumBlockCount(kMaxLogBlocks);
    logs_->setPlaceholderText(tr("Select a container and choose Logs."));
    auto* splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(list_);
    splitter->addWidget(logs_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(bar);
    layout->addWidget(splitter, 1);
    connect(refreshButton, &QToolButton::clicked, this, &DockerPanel::refresh);
    connect(start_, &QToolButton::clicked, this, [this] { act(DockerAction::Start); });
    connect(stop_, &QToolButton::clicked, this, [this] { act(DockerAction::Stop); });
    connect(restart_, &QToolButton::clicked, this, [this] { act(DockerAction::Restart); });
    connect(logsButton_, &QToolButton::clicked, this, [this] { act(DockerAction::Logs); });
    connect(list_, &QTreeWidget::currentItemChanged, this, &DockerPanel::updateButtons);
    updateButtons();
}

DockerPanel::~DockerPanel() {
    if (process_) {
        process_->disconnect(this);
        process_->kill();
    }
}

void DockerPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!loaded_) {
        loaded_ = true;
        refresh();
    }
}

// docker 的路徑在工作執行緒找：PATH 的每個目錄都要檢查 / Find docker on a worker, since every PATH entry is checked.
void DockerPanel::withCommand(std::function<void()> next) {
    if (!command_.isEmpty()) {
        next();
        return;
    }
    if (resolving_) {
        return;
    }
    resolving_ = true;
    updateButtons();
    summary_->setText(tr("Looking for Docker…"));
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, next = std::move(next)] {
        watcher->deleteLater();
        resolving_ = false;
        const QString program = watcher->result();
        if (program.isEmpty()) {
            summary_->setText(tr("The docker command was not found on PATH."));
            updateButtons();
            return;
        }
        command_ = {program};
        next();
    });
    watcher->setFuture(QtConcurrent::run([project = project_] {
        return trustedClient(QStringLiteral("docker"), QProcessEnvironment::systemEnvironment(), project);
    }));
}

void DockerPanel::runDocker(const QStringList& arguments, qsizetype limit, int timeoutMs, Done done) {
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(command_.first());
    process->setArguments(command_.mid(1) + arguments);
    process->setWorkingDirectory(QDir::homePath());
    // 清單只讀 JSON；其他動作把錯誤一起收進來，好顯示原因
    // The list reads JSON only. Other actions merge stderr so a failure can show its reason.
    if (arguments == dockerListArguments()) {
        process->setStandardErrorFile(QProcess::nullDevice());
    } else {
        process->setProcessChannelMode(QProcess::MergedChannels);
    }
    auto output = std::make_shared<QByteArray>();
    auto failed = std::make_shared<bool>(false);
    connect(process, &QProcess::readyReadStandardOutput, process, [process, output, failed, limit] {
        output->append(process->readAllStandardOutput());
        if (output->size() > limit) {
            *failed = true;
            process->kill();
        }
    });
    QTimer::singleShot(timeoutMs, process, [process, failed] {
        *failed = true;
        process->kill();
    });
    const auto finish = [this, process, output, failed, done = std::move(done)](bool ok) {
        process->disconnect(this);
        process->deleteLater();
        process_ = nullptr;
        updateButtons();
        done(ok && !*failed, *output);
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(false);
        }
    });
    process->start();
    updateButtons();
}

void DockerPanel::refresh() {
    if (process_ || resolving_) {
        return;
    }
    withCommand([this] {
        summary_->setText(tr("Loading containers…"));
        runDocker(dockerListArguments(), kMaxDockerListBytes, kListTimeoutMs, [this](bool ok, const QByteArray& output) {
            const auto containers = ok ? parseDockerContainers(output) : std::nullopt;
            if (!ok) {
                summary_->setText(tr("Docker did not answer. Start Docker, then refresh."));
            } else if (!containers) {
                summary_->setText(tr("docker ps returned output that could not be read."));
            } else {
                display(*containers);
            }
        });
    });
}

void DockerPanel::act(DockerAction action) {
    auto* item = list_->currentItem();
    const QStringList arguments = item ? dockerActionArguments(action, item->data(kName, kIdRole).toString()) : QStringList();
    if (arguments.isEmpty() || process_) {
        return;
    }
    const QString name = item->text(kName);
    if (action == DockerAction::Logs) {
        logs_->setPlainText(tr("Loading the logs of %1…").arg(name));
        runDocker(arguments, kMaxDockerLogBytes, kListTimeoutMs, [this, name](bool ok, const QByteArray& output) {
            logs_->setPlainText(QString::fromUtf8(output));
            logs_->verticalScrollBar()->setValue(logs_->verticalScrollBar()->maximum());
            if (!ok) {
                emit message(tr("The logs of %1 could not be read completely.").arg(name));
            }
        });
        return;
    }
    summary_->setText(tr("Updating %1…").arg(name));
    runDocker(arguments, kMaxDockerLogBytes, kActionTimeoutMs, [this, action, name](bool ok, const QByteArray& output) {
        emit message(actionMessage(action, ok, name, output));
        refresh();
    });
}

void DockerPanel::display(const QList<DockerContainer>& containers) {
    const QString selected = list_->currentItem() ? list_->currentItem()->data(kName, kIdRole).toString() : QString();
    list_->clear();
    QTreeWidgetItem* current = nullptr;
    for (const auto& container : containers) {
        auto* item = new QTreeWidgetItem(list_, {container.name, container.image, container.state, container.status,
                                                 container.ports});
        item->setData(kName, kIdRole, container.id);
        item->setData(kName, kRunningRole, container.running());
        if (container.id == selected) {
            current = item;
        }
    }
    list_->setCurrentItem(current ? current : list_->topLevelItem(0));
    const int count = static_cast<int>(containers.size());
    summary_->setText(tr("%n container(s)", nullptr, count));
    updateButtons();
}

void DockerPanel::updateButtons() {
    const auto* item = list_->currentItem();
    const bool idle = !process_ && !resolving_;
    const bool running = item && item->data(kName, kRunningRole).toBool();
    start_->setEnabled(idle && item && !running);
    stop_->setEnabled(idle && running);
    restart_->setEnabled(idle && running);
    logsButton_->setEnabled(idle && item);
}

}  // namespace je
