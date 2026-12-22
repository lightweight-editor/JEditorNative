#include "ui/DockerPanel.h"

#include "core/ProcessCleanup.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>

namespace je {

namespace {

constexpr int kListTimeoutMs = 30000;
// docker stop 預設等容器 10 秒再強制結束；留足時間 / docker stop waits 10 s before killing a container, so allow ample time.
constexpr int kActionTimeoutMs = 120000;
// compose up 可能要先下載映像 / compose up may have to pull images first.
constexpr int kComposeTimeoutMs = 10 * 60 * 1000;
constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kRunningRole = Qt::UserRole + 2;
constexpr int kComposeRole = Qt::UserRole + 3;
constexpr int kMaxLogBlocks = 5000;
constexpr qsizetype kMaxErrorChars = 300;
constexpr int kShortIdChars = 12;
constexpr int kRemovableRole = Qt::UserRole + 4;
enum Page { kContainersPage, kImagesPage, kVolumesPage, kNetworksPage };
enum Column { kName, kImage, kState, kStatus, kPorts };

// 錯誤訊息用實際使用的引擎名稱，Podman 使用者才不會看到 Docker / Errors name the engine in use, so Podman users never read "Docker".
QString actionMessage(DockerAction action, bool ok, const QString& name, const QByteArray& output, ContainerEngine engine) {
    if (!ok) {
        return DockerPanel::tr("%1 could not change %2: %3")
            .arg(containerEngineDisplayName(engine), name, QString::fromUtf8(output).simplified().left(kMaxErrorChars));
    }
    switch (action) {
    case DockerAction::Start: return DockerPanel::tr("Started %1").arg(name);
    case DockerAction::Stop: return DockerPanel::tr("Stopped %1").arg(name);
    case DockerAction::Restart: return DockerPanel::tr("Restarted %1").arg(name);
    case DockerAction::Logs: break;
    }
    return {};
}

QToolButton* toolButton(QWidget* parent, QHBoxLayout* bar, IconId id, const QString& text, IconTone tone = IconTone::Normal) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    bar->addWidget(button);
    return showIconOnly(button, id, tone);
}

// 映像、磁碟區或網路的一列：欄位、移除用的 ID、對話框裡的名稱 / One image, volume or network row: columns, removal ID and display name.
struct ResourceRow {
    QStringList columns;
    QString id;
    QString label;
    bool removable = true;
};

QList<ResourceRow> imageRows(const QList<DockerImage>& images) {
    QList<ResourceRow> rows;
    for (const auto& image : images) {
        const QString shortId = image.id.mid(image.id.indexOf(u':') + 1, kShortIdChars);
        const bool dangling = image.repository == QLatin1String("<none>");
        rows.append({{image.repository, image.tag, shortId, image.created, image.size}, image.id,
                     dangling ? shortId : image.repository + u':' + image.tag});
    }
    return rows;
}

QList<ResourceRow> resourceRows(const QList<DockerResource>& resources, bool networks, ContainerEngine engine) {
    QList<ResourceRow> rows;
    for (const auto& resource : resources) {
        QStringList columns{resource.name, resource.driver, resource.scope};
        if (networks) {
            columns.append(resource.id.left(kShortIdChars));
        }
        // 沒有 ID 的網路無法安全地指名移除 / A network without an ID cannot be named safely for removal.
        const bool removable = !networks || (!builtInDockerNetwork(resource.name, engine) && !resource.id.isEmpty());
        rows.append({columns, resource.id, resource.name, removable});
    }
    return rows;
}

void fill(QTreeWidget* view, const QList<ResourceRow>& rows) {
    view->clear();
    for (const auto& row : rows) {
        auto* item = new QTreeWidgetItem(view, row.columns);
        item->setData(0, kIdRole, row.id);
        item->setData(0, Qt::ToolTipRole, row.label);
        item->setData(0, kRemovableRole, row.removable);
    }
    view->setCurrentItem(view->topLevelItem(0));
}

ContainerEngine storedEngine() {
    return containerEngineFromKey(openSettings()->value(QLatin1String(kContainerEngineKey)).toString());
}

QString notFoundMessage(ContainerEngine choice) {
    switch (choice) {
    case ContainerEngine::Automatic: break;
    case ContainerEngine::Docker: return DockerPanel::tr("The docker command was not found on PATH.");
    case ContainerEngine::Podman: return DockerPanel::tr("The podman command was not found on PATH.");
    }
    return DockerPanel::tr("Neither docker nor podman was found on PATH.");
}

QTreeWidget* tree(QWidget* parent, const QStringList& headers) {
    auto* view = new QTreeWidget(parent);
    view->setHeaderLabels(headers);
    view->setUniformRowHeights(true);
    view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    return view;
}

}  // namespace

DockerRunner::DockerRunner(QObject* parent) : QObject(parent) {}

DockerRunner::~DockerRunner() {
    // 子程序若仍在執行，QProcess 的解構會在介面執行緒等它結束；改交給事件迴圈回收。
    // A still-running child would make QProcess's destructor wait on the UI thread; let the event loop reap it.
    retireProcess(process_, this);
}

void DockerRunner::run(const QStringList& command, const QStringList& arguments, qsizetype limit, int timeoutMs,
                       bool jsonOnly, Done done) {
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(command.first());
    process->setArguments(command.mid(1) + arguments);
    process->setWorkingDirectory(workingDirectory_.isEmpty() ? QDir::homePath() : workingDirectory_);
    process->setProcessEnvironment(environment_);
    if (jsonOnly) {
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
        emit busyChanged();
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
    emit busyChanged();
}

DockerPanel::DockerPanel(const QString& project, QStringList command, QWidget* parent)
    : QWidget(parent), project_(project), command_(std::move(command)), fixedCommand_(!command_.isEmpty()),
      runner_(new DockerRunner(this)), pages_(new QTabWidget(this)), summary_(new QLabel(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    auto* refreshButton = toolButton(this, bar, IconId::Refresh, tr("Refresh"));
    start_ = toolButton(this, bar, IconId::Run, tr("Start"), IconTone::Success);
    stop_ = toolButton(this, bar, IconId::Stop, tr("Stop"), IconTone::Error);
    restart_ = toolButton(this, bar, IconId::Rerun, tr("Restart"));
    logsButton_ = toolButton(this, bar, IconId::Log, tr("Logs"));
    remove_ = toolButton(this, bar, IconId::Trash, tr("Remove"));
    composeUp_ = toolButton(this, bar, IconId::ArrowUp, tr("Compose Up"));
    composeDown_ = toolButton(this, bar, IconId::ArrowDown, tr("Compose Down"));
    bar->addWidget(summary_, 1);
    engineBox_ = createEngineBox();
    bar->addWidget(engineBox_);
    pages_->addTab(createContainersPage(), tr("Containers"));
    pages_->addTab(createImagesPage(), tr("Images"));
    volumes_ = resourceTree(QStringLiteral("dockerVolumes"), {tr("Volume"), tr("Driver"), tr("Scope")});
    pages_->addTab(volumes_, tr("Volumes"));
    networks_ = resourceTree(QStringLiteral("dockerNetworks"), {tr("Network"), tr("Driver"), tr("Scope"), tr("Network ID")});
    pages_->addTab(networks_, tr("Networks"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(bar);
    layout->addWidget(pages_, 1);
    connect(refreshButton, &QToolButton::clicked, this, &DockerPanel::refresh);
    connect(start_, &QToolButton::clicked, this, [this] { act(DockerAction::Start); });
    connect(stop_, &QToolButton::clicked, this, [this] { act(DockerAction::Stop); });
    connect(restart_, &QToolButton::clicked, this, [this] { act(DockerAction::Restart); });
    connect(logsButton_, &QToolButton::clicked, this, [this] { act(DockerAction::Logs); });
    connect(remove_, &QToolButton::clicked, this, &DockerPanel::removeSelected);
    connect(composeUp_, &QToolButton::clicked, this, [this] { compose(true); });
    connect(composeDown_, &QToolButton::clicked, this, [this] { compose(false); });
    connect(pages_, &QTabWidget::currentChanged, this, &DockerPanel::updateButtons);
    connect(runner_, &DockerRunner::busyChanged, this, &DockerPanel::updateButtons);
    updateButtons();
}

QWidget* DockerPanel::createContainersPage() {
    auto* splitter = new QSplitter(Qt::Vertical, this);
    list_ = tree(splitter, {tr("Container"), tr("Image"), tr("State"), tr("Status"), tr("Ports")});
    list_->setObjectName(QStringLiteral("dockerContainers"));
    logs_ = new QPlainTextEdit(splitter);
    logs_->setReadOnly(true);
    logs_->setMaximumBlockCount(kMaxLogBlocks);
    logs_->setPlaceholderText(tr("Select a container and choose Logs."));
    splitter->addWidget(list_);
    splitter->addWidget(logs_);
    connect(list_, &QTreeWidget::currentItemChanged, this, &DockerPanel::updateButtons);
    return splitter;
}

// 選擇存在設定裡；替身指令時只決定參數與格式 / The choice is kept in the settings; with a stand-in it only picks arguments and formats.
QComboBox* DockerPanel::createEngineBox() {
    auto* box = new QComboBox(this);
    box->setObjectName(QStringLiteral("dockerEngine"));
    box->setToolTip(tr("Container engine"));
    box->setAccessibleName(box->toolTip());
    box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    box->addItem(tr("Automatic"), containerEngineKey(ContainerEngine::Automatic));
    box->addItem(QStringLiteral("Docker"), containerEngineKey(ContainerEngine::Docker));
    box->addItem(QStringLiteral("Podman"), containerEngineKey(ContainerEngine::Podman));
    const ContainerEngine choice = storedEngine();
    box->setCurrentIndex(std::max(0, box->findData(containerEngineKey(choice))));
    if (fixedCommand_) {
        engine_ = choice == ContainerEngine::Automatic ? containerEngineForProgram(command_.first()) : choice;
    }
    connect(box, &QComboBox::currentIndexChanged, this, &DockerPanel::changeEngine);
    return box;
}

// 換引擎就清掉舊清單並重新找程式；按鈕在忙時停用，所以不會和執行中的程序交錯。
// Switching engines clears the old lists and finds the program again. The box is disabled while busy,
// so a switch never overlaps a running process.
void DockerPanel::changeEngine() {
    const ContainerEngine choice = containerEngineFromKey(engineBox_->currentData().toString());
    openSettings()->setValue(QLatin1String(kContainerEngineKey), containerEngineKey(choice));
    if (fixedCommand_) {
        engine_ = choice == ContainerEngine::Automatic ? containerEngineForProgram(command_.first()) : choice;
    } else {
        command_.clear();
    }
    for (QTreeWidget* view : {list_, images_, volumes_, networks_}) {
        view->clear();
    }
    logs_->clear();
    containerSummary_.clear();
    summary_->clear();
    updateButtons();
    if (loaded_) {
        refresh();
    }
}

QWidget* DockerPanel::createImagesPage() {
    images_ = resourceTree(QStringLiteral("dockerImages"), {tr("Repository"), tr("Tag"), tr("Image ID"), tr("Created"), tr("Size")});
    return images_;
}

QTreeWidget* DockerPanel::resourceTree(const QString& name, const QStringList& headers) {
    auto* view = tree(this, headers);
    view->setRootIsDecorated(false);
    view->setObjectName(name);
    connect(view, &QTreeWidget::currentItemChanged, this, &DockerPanel::updateButtons);
    return view;
}

void DockerPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!loaded_) {
        loaded_ = true;
        findCompose();
        refresh();
    }
}

// 在工作執行緒找專案根目錄的 Compose 檔 / Look for the project's Compose file on a worker.
void DockerPanel::findCompose() {
    if (composeSearched_) {
        return;
    }
    composeSearched_ = true;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        composeFile_ = watcher->result();
        const QString tip = composeFile_.isEmpty() ? tr("No compose.yaml or docker-compose.yml in the project root.")
                                                   : QDir::toNativeSeparators(composeFile_);
        composeUp_->setToolTip(tip);
        composeDown_->setToolTip(tip);
        updateButtons();
    });
    watcher->setFuture(QtConcurrent::run([project = project_] { return findComposeFile(project); }));
}

// down 會移除整個堆疊的容器與網路，先確認 / down removes the stack's containers and networks, so confirm first.
void DockerPanel::compose(bool up) {
    if (composeFile_.isEmpty() || runner_->busy()) {
        return;
    }
    if (up) {
        withCommand([this] { runCompose(true); });
        return;
    }
    auto* box = new QMessageBox(QMessageBox::Question, tr("Compose Down"),
                                tr("Stop and remove the containers and networks of %1?")
                                    .arg(QDir::toNativeSeparators(composeFile_)),
                                QMessageBox::Yes | QMessageBox::No, this);
    box->setDefaultButton(QMessageBox::No);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [this](int result) {
        if (result == QMessageBox::Yes) {
            withCommand([this] { runCompose(false); });
        }
    });
    box->open();
}

void DockerPanel::runCompose(bool up) {
    const QStringList arguments = dockerComposeFileArguments(composeFile_, up);
    if (arguments.isEmpty() || runner_->busy()) {
        return;
    }
    pages_->setCurrentIndex(0);
    const QString program = containerEngineName(engine_);
    logs_->setPlainText(up ? tr("Running %1 compose up…").arg(program) : tr("Running %1 compose down…").arg(program));
    runner_->run(command_, arguments, kMaxDockerLogBytes, kComposeTimeoutMs, false, [this, up, program](bool ok, const QByteArray& output) {
        logs_->setPlainText(QString::fromUtf8(output));
        if (ok) {
            emit message(up ? tr("The Compose stack is up") : tr("The Compose stack is down"));
        } else {
            emit message(tr("%1 compose failed. Its output is in the log pane.").arg(program));
        }
        refresh();
    });
}

// docker 或 podman 的路徑在工作執行緒找：PATH 的每個目錄都要檢查。自動時先找 docker。
// Find docker or podman on a worker, since every PATH entry is checked. Automatic tries docker first.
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
    summary_->setText(tr("Looking for a container engine…"));
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, next = std::move(next)]() mutable {
        watcher->deleteLater();
        resolved(watcher->result(), std::move(next));
    });
    watcher->setFuture(QtConcurrent::run([project = project_, choice = storedEngine()] {
        return containerClient(choice, QProcessEnvironment::systemEnvironment(), project);
    }));
}

// 實際路徑決定格式：docker 若是指向 podman 的連結，就照 Podman 讀。
// The resolved path decides the format: a docker link that points at podman is read as Podman.
void DockerPanel::resolved(const QString& program, std::function<void()> next) {
    resolving_ = false;
    if (program.isEmpty()) {
        summary_->setText(notFoundMessage(storedEngine()));
        updateButtons();
        return;
    }
    command_ = {program};
    engine_ = containerEngineForProgram(program);
    next();
}

// 先讀容器，再讀映像；同一時間只有一個 docker 程序 / Containers first, then images: one docker process at a time.
void DockerPanel::refresh() {
    if (runner_->busy() || resolving_) {
        return;
    }
    withCommand([this] {
        summary_->setText(tr("Loading containers…"));
        runner_->run(command_, dockerListArguments(engine_), kMaxDockerListBytes, kListTimeoutMs, true,
                     [this](bool ok, const QByteArray& output) {
            const auto containers = ok ? parseDockerContainers(output) : std::nullopt;
            if (!ok) {
                summary_->setText(engine_ == ContainerEngine::Podman
                                      ? tr("Podman did not answer. Start the Podman machine, then refresh.")
                                      : tr("Docker did not answer. Start Docker, then refresh."));
            } else if (!containers) {
                summary_->setText(tr("%1 ps returned output that could not be read.").arg(containerEngineName(engine_)));
            } else {
                display(*containers);
                loadImages();
            }
        });
    });
}

// 映像 → 磁碟區 → 網路，一個接一個 / Images, then volumes, then networks, one after another.
void DockerPanel::loadImages() {
    runner_->run(command_, dockerImageListArguments(engine_), kMaxDockerListBytes, kListTimeoutMs, true,
                 [this](bool ok, const QByteArray& output) {
        const auto images = ok ? parseDockerImages(output) : std::nullopt;
        fill(images_, images ? imageRows(*images) : QList<ResourceRow>());
        loadVolumes();
    });
}

void DockerPanel::loadVolumes() {
    runner_->run(command_, dockerVolumeListArguments(engine_), kMaxDockerListBytes, kListTimeoutMs, true,
                 [this](bool ok, const QByteArray& output) {
        const auto volumes = ok ? parseDockerVolumes(output) : std::nullopt;
        fill(volumes_, volumes ? resourceRows(*volumes, false, engine_) : QList<ResourceRow>());
        loadNetworks();
    });
}

void DockerPanel::loadNetworks() {
    runner_->run(command_, dockerNetworkListArguments(engine_), kMaxDockerListBytes, kListTimeoutMs, true,
                 [this](bool ok, const QByteArray& output) {
        const auto networks = ok ? parseDockerNetworks(output) : std::nullopt;
        fill(networks_, networks ? resourceRows(*networks, true, engine_) : QList<ResourceRow>());
        summary_->setText(QStringList{containerSummary_, tr("%n image(s)", nullptr, images_->topLevelItemCount()),
                                      tr("%n volume(s)", nullptr, volumes_->topLevelItemCount()),
                                      tr("%n network(s)", nullptr, networks_->topLevelItemCount())}
                              .join(QStringLiteral(" · ")));
        updateButtons();
    });
}

void DockerPanel::act(DockerAction action) {
    auto* item = list_->currentItem();
    if (!item || runner_->busy()) {
        return;
    }
    const QString compose = item->data(kName, kComposeRole).toString();
    const QStringList arguments = compose.isEmpty() ? dockerActionArguments(action, item->data(kName, kIdRole).toString())
                                                    : dockerComposeArguments(action, compose);
    if (arguments.isEmpty()) {
        return;
    }
    const QString name = item->text(kName);
    if (action == DockerAction::Logs) {
        logs_->setPlainText(tr("Loading the logs of %1…").arg(name));
        runner_->run(command_, arguments, kMaxDockerLogBytes, kListTimeoutMs, false, [this, name](bool ok, const QByteArray& output) {
            logs_->setPlainText(QString::fromUtf8(output));
            logs_->verticalScrollBar()->setValue(logs_->verticalScrollBar()->maximum());
            if (!ok) {
                emit message(tr("The logs of %1 could not be read completely.").arg(name));
            }
        });
        return;
    }
    summary_->setText(tr("Updating %1…").arg(name));
    runner_->run(command_, arguments, kMaxDockerLogBytes, kActionTimeoutMs, false,
                 [this, action, name](bool ok, const QByteArray& output) {
        emit message(actionMessage(action, ok, name, output, engine_));
        refresh();
    });
}

// 移除無法復原，先確認；對話框不阻塞事件迴圈 / Removal cannot be undone, so confirm first without blocking the event loop.
void DockerPanel::removeSelected() {
    const int page = pages_->currentIndex();
    QTreeWidget* view = page == kImagesPage ? images_ : page == kVolumesPage ? volumes_ : page == kNetworksPage ? networks_ : nullptr;
    auto* item = view ? view->currentItem() : nullptr;
    if (!item || !item->data(0, kRemovableRole).toBool() || runner_->busy()) {
        return;
    }
    const QString id = item->data(0, kIdRole).toString();
    const QStringList arguments = page == kImagesPage    ? dockerRemoveImageArguments(id, engine_)
                                  : page == kVolumesPage ? dockerRemoveVolumeArguments(id)
                                                         : dockerRemoveNetworkArguments(id);
    if (arguments.isEmpty()) {
        return;
    }
    const QString name = item->data(0, Qt::ToolTipRole).toString();
    auto* box = new QMessageBox(QMessageBox::Question, tr("Remove"), tr("Remove %1? This cannot be undone.").arg(name),
                                QMessageBox::Yes | QMessageBox::No, this);
    box->setDefaultButton(QMessageBox::No);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [this, arguments, name](int result) {
        if (result != QMessageBox::Yes || runner_->busy()) {
            return;
        }
        runner_->run(command_, arguments, kMaxDockerLogBytes, kActionTimeoutMs, false, [this, name](bool ok, const QByteArray& output) {
            emit message(ok ? tr("Removed %1").arg(name)
                            : tr("%1 could not remove %2: %3")
                                  .arg(containerEngineDisplayName(engine_), name,
                                       QString::fromUtf8(output).simplified().left(kMaxErrorChars)));
            refresh();
        });
    });
    box->open();
}

void DockerPanel::display(const QList<DockerContainer>& containers) {
    const auto* current = list_->currentItem();
    const QString selected = current ? current->data(kName, kIdRole).toString() + current->data(kName, kComposeRole).toString() : QString();
    list_->clear();
    QHash<QString, QTreeWidgetItem*> projects;
    QTreeWidgetItem* restore = nullptr;
    for (const auto& container : containers) {
        QTreeWidgetItem* parent = projects.value(container.compose);
        if (!container.compose.isEmpty() && !parent) {
            parent = new QTreeWidgetItem(list_, {container.compose, tr("Compose project")});
            parent->setData(kName, kComposeRole, container.compose);
            projects.insert(container.compose, parent);
            restore = container.compose == selected ? parent : restore;
        }
        const QStringList columns{container.name, container.image, container.state, container.status, container.ports};
        auto* item = parent ? new QTreeWidgetItem(parent, columns) : new QTreeWidgetItem(list_, columns);
        item->setData(kName, kIdRole, container.id);
        item->setData(kName, kRunningRole, container.running());
        restore = container.id == selected ? item : restore;
    }
    for (auto* project : std::as_const(projects)) {
        int running = 0;
        for (int i = 0; i < project->childCount(); ++i) {
            running += project->child(i)->data(kName, kRunningRole).toBool() ? 1 : 0;
        }
        project->setText(kState, tr("%1 of %2 running").arg(running).arg(project->childCount()));
        project->setData(kName, kRunningRole, running > 0);
        project->setExpanded(true);
    }
    list_->setCurrentItem(restore ? restore : list_->topLevelItem(0));
    containerSummary_ = tr("%n container(s)", nullptr, static_cast<int>(containers.size()));
    summary_->setText(containerSummary_);
    updateButtons();
}

void DockerPanel::updateButtons() {
    const bool idle = !runner_->busy() && !resolving_;
    const bool containers = pages_->currentIndex() == kContainersPage;
    const auto* item = list_->currentItem();
    const bool running = item && item->data(kName, kRunningRole).toBool();
    const bool compose = item && !item->data(kName, kComposeRole).toString().isEmpty();
    start_->setEnabled(idle && containers && item && (compose || !running));
    stop_->setEnabled(idle && containers && running);
    restart_->setEnabled(idle && containers && running);
    logsButton_->setEnabled(idle && containers && item);
    const auto* view = qobject_cast<QTreeWidget*>(pages_->currentWidget());
    const auto* resource = !containers && view ? view->currentItem() : nullptr;
    remove_->setEnabled(idle && resource && resource->data(0, kRemovableRole).toBool());
    composeUp_->setEnabled(idle && !composeFile_.isEmpty());
    composeDown_->setEnabled(idle && !composeFile_.isEmpty());
    engineBox_->setEnabled(idle);
}

}  // namespace je
