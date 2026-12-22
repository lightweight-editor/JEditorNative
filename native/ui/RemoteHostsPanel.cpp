#include "ui/RemoteHostsPanel.h"
#include "ui/ItemViewKeys.h"

#include "core/BackgroundTasks.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <utility>

namespace je {

namespace {

using Action = RemoteRequest::Action;

QString actionTitle(Action action) {
    switch (action) {
    case Action::List: return RemoteHostsPanel::tr("Browse remote files");
    case Action::Run: return RemoteHostsPanel::tr("Run remote script");
    case Action::Upload: return RemoteHostsPanel::tr("Upload file");
    case Action::Download: return RemoteHostsPanel::tr("Download file");
    }
    return {};
}

QString childPath(const QString& parent, const QString& name) {
    return parent.isEmpty() ? name : parent + u'/' + name;
}

QPushButton* button(QHBoxLayout* row, const QString& name, const QString& label) {
    auto* control = new QPushButton(label);
    control->setObjectName(name);
    row->addWidget(control);
    return control;
}

QLineEdit* readOnlyPath(const QString& path) {
    auto* edit = new QLineEdit(path);
    edit->setReadOnly(true);
    edit->setCursorPosition(0);
    return edit;
}

class Confirmation final : public QDialog {
public:
    Confirmation(const RemoteRequest& request, QWidget* parent) : QDialog(parent) {
        const auto& host = request.host;
        const auto action = request.action;
        setObjectName("remoteConfirm");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(actionTitle(action));
        setMinimumWidth(scaled(480));
        auto* layout = new QVBoxLayout(this);
        auto* form = new QFormLayout;
        layout->addLayout(form);
        form->addRow(RemoteHostsPanel::tr("Connection:"), readOnlyPath(host.destination()));
        form->addRow(RemoteHostsPanel::tr("Remote file:"), readOnlyPath(host.root + u'/' + request.path));
        auto* note = new QLabel;
        note->setWordWrap(true);
        if (action == Action::Run) {
            form->addRow(RemoteHostsPanel::tr("Python executable:"), readOnlyPath(host.python));
            arguments_ = new QLineEdit;
            arguments_->setObjectName("remoteArguments");
            form->addRow(RemoteHostsPanel::tr("Script arguments:"), arguments_);
            note->setText(RemoteHostsPanel::tr("Runs the remote copy without uploading. Other processes can see the arguments. Omit secrets."));
        } else {
            form->addRow(RemoteHostsPanel::tr("Local file:"), readOnlyPath(QDir::toNativeSeparators(host.localPath(request.path))));
            note->setText(action == Action::Upload
                              ? RemoteHostsPanel::tr("Upload the saved file and replace any remote copy? The file limit is 4 MiB.")
                              : RemoteHostsPanel::tr("Download this file and replace any local copy? The file limit is 4 MiB."));
        }
        layout->addWidget(note);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        buttons->button(QDialogButtonBox::Ok)->setText(actionTitle(action));
        buttons->button(QDialogButtonBox::Ok)->setAutoDefault(false);
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

    QStringList arguments() const {
        return arguments_ ? QProcess::splitCommand(arguments_->text()) : QStringList();
    }

private:
    QLineEdit* arguments_ = nullptr;
};

}  // namespace

RemoteHostsPanel::RemoteHostsPanel(Hooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)), profile_(new QComboBox), location_(readOnlyPath({})),
      files_(new QTreeWidget), status_(new QLabel) {
    setObjectName("remoteHosts");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    layout->setSpacing(scaled(4));
    addControls(layout);
    files_->setObjectName("remoteFiles");
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    files_->setHeaderLabels({tr("Name"), tr("Size"), tr("Modified")});
    files_->header()->setStretchLastSection(false);
    files_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    files_->setColumnWidth(1, scaled(100));
    files_->setColumnWidth(2, scaled(160));
    layout->addWidget(files_, 1);
    status_->setObjectName("remoteStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(status_);
    activateOnReturn(files_);
    connect(files_, &QTreeWidget::itemActivated, this, &RemoteHostsPanel::activateDirectory);
    connect(files_, &QTreeWidget::itemSelectionChanged, this, &RemoteHostsPanel::updateButtons);
    connect(profile_, &QComboBox::currentIndexChanged, this, &RemoteHostsPanel::resetDirectory);
    resetDirectory();
}

RemoteHostsPanel::~RemoteHostsPanel() {
    if (job_) {
        job_->cancel();
    }
}

void RemoteHostsPanel::addControls(QVBoxLayout* layout) {
    auto* top = new QHBoxLayout;
    layout->addLayout(top);
    profile_->setObjectName("remoteProfile");
    profile_->setAccessibleName(tr("Remote Interpreter"));
    profile_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    top->addWidget(profile_, 1);
    auto* configure = button(top, "remoteConfigure", tr("Configure…"));
    refresh_ = button(top, "remoteRefresh", tr("Refresh"));
    stop_ = button(top, "remoteStop", tr("Stop"));

    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    up_ = button(row, "remoteUp", tr("Up"));
    location_->setObjectName("remoteDirectory");
    location_->setAccessibleName(tr("Remote project folder"));
    row->addWidget(location_, 1);
    upload_ = button(row, "remoteUpload", tr("Upload…"));
    download_ = button(row, "remoteDownload", tr("Download…"));
    run_ = button(row, "remoteRun", tr("Run…"));
    upload_->setToolTip(tr("Upload the selected mapped file or the current editor file."));
    run_->setToolTip(tr("Run the remote copy of the selected Python file or the current editor file."));

    connect(configure, &QPushButton::clicked, this, &RemoteHostsPanel::configureRequested);
    connect(refresh_, &QPushButton::clicked, this, [this] { submit({selectedHost(), Action::List, directory_}); });
    connect(up_, &QPushButton::clicked, this, [this] {
        const auto slash = directory_.lastIndexOf(u'/');
        submit({selectedHost(), Action::List, slash < 0 ? QString() : directory_.left(slash)});
    });
    connect(stop_, &QPushButton::clicked, this, &RemoteHostsPanel::cancel);
    connect(upload_, &QPushButton::clicked, this, [this] { choose(Action::Upload); });
    connect(download_, &QPushButton::clicked, this, [this] { choose(Action::Download); });
    connect(run_, &QPushButton::clicked, this, [this] { choose(Action::Run); });
}

void RemoteHostsPanel::refreshProfiles(const QString& project) {
    const auto hosts = remoteHosts(project);
    if (project == project_ && profiles_ == hosts) {
        return;
    }
    const auto previous = selectedHost();
    project_ = project;
    profiles_ = hosts;
    const QSignalBlocker blocker(profile_);
    profile_->clear();
    for (const auto& host : profiles_) {
        profile_->addItem(host.name + QStringLiteral("   ") + host.destination());
    }
    const auto index = profiles_.indexOf(previous);
    if (index >= 0) {
        profile_->setCurrentIndex(static_cast<int>(index));
    }
    resetDirectory();
}

RemoteHost RemoteHostsPanel::selectedHost() const {
    return profiles_.value(profile_->currentIndex());
}

QString RemoteHostsPanel::selectedFile() const {
    auto* item = files_->currentItem();
    return item && item->isSelected() && !item->data(0, Qt::UserRole).toBool() ? childPath(directory_, item->text(0)) : QString();
}

void RemoteHostsPanel::resetDirectory() {
    cancel();
    directory_.clear();
    files_->clear();
    location_->setText(selectedHost().root);
    if (profiles_.isEmpty()) {
        status_->setText(project_.isEmpty() ? tr("Open a project to configure remote interpreters.")
                                           : tr("Configure an SSH host or a local Docker container for this project."));
    } else {
        status_->setText(tr("Choose Refresh to browse. Transfers and runs require confirmation."));
    }
    updateButtons();
}

void RemoteHostsPanel::updateButtons() {
    const bool available = !job_ && !confirmation_ && profile_->currentIndex() >= 0;
    refresh_->setEnabled(available);
    up_->setEnabled(available && !directory_.isEmpty());
    upload_->setEnabled(available);
    download_->setEnabled(available && !selectedFile().isEmpty());
    run_->setEnabled(available);
    stop_->setEnabled(job_ != nullptr);
}

void RemoteHostsPanel::activateDirectory(QTreeWidgetItem* item) {
    if (item && item->data(0, Qt::UserRole).toBool()) {
        submit({selectedHost(), Action::List, childPath(directory_, item->text(0))});
    }
}

void RemoteHostsPanel::choose(Action action) {
    const auto host = selectedHost();
    auto path = selectedFile();
    if (path.isEmpty() && action != Action::Download) {
        path = host.relativeFile(hooks_.currentFile());
    }
    if (path.isEmpty()) {
        status_->setText(tr("Select a mapped file or open a project file. Hidden files and links are excluded."));
        return;
    }
    if (action == Action::Run && !path.endsWith(".py", Qt::CaseInsensitive) && !path.endsWith(".pyw", Qt::CaseInsensitive)) {
        status_->setText(tr("Open a Python file in this project first."));
        return;
    }
    confirm({host, action, path});
}

void RemoteHostsPanel::rerun(const RemoteHost& host, const QString& path) {
    const auto index = profiles_.indexOf(host);
    if (index < 0 || job_ || confirmation_) {
        status_->setText(tr("Check the project and interpreter, then run the script again."));
        return;
    }
    profile_->setCurrentIndex(static_cast<int>(index));
    confirm({host, Action::Run, path});
}

bool RemoteHostsPanel::transferAllowed(const RemoteRequest& request) {
    const auto local = request.host.localPath(request.path);
    if (request.action == Action::Upload && hooks_.modified(local)) {
        status_->setText(tr("Save the local file before uploading."));
        return false;
    }
    if (request.action == Action::Download && hooks_.isOpen(local)) {
        status_->setText(tr("Close the local file before downloading."));
        return false;
    }
    return true;
}

void RemoteHostsPanel::confirm(RemoteRequest request) {
    if (job_ || confirmation_ || selectedHost() != request.host || !transferAllowed(request)) {
        return;
    }
    auto* dialog = new Confirmation(request, this);
    confirmation_ = dialog;
    updateButtons();
    connect(dialog, &QDialog::finished, this, [this, dialog, request](int answer) mutable {
        confirmation_.clear();
        updateButtons();
        if (answer == QDialog::Accepted) {
            request.arguments = dialog->arguments();
            submit(std::move(request));
        }
    });
    dialog->open();
}

void RemoteHostsPanel::submit(RemoteRequest request) {
    if (job_ || confirmation_ || selectedHost() != request.host || !transferAllowed(request)) {
        return;
    }
    auto* watcher = new QFutureWatcher<RemoteResult>(this);
    job_ = watcher;
    updateButtons();
    const auto title = actionTitle(request.action) + QStringLiteral(" · ") + request.host.name;
    status_->setText(title);
    BackgroundTasks::instance().watch(watcher, title, [this, watcher] {
        if (job_ == watcher) {
            cancel();
        }
    });
    connect(watcher, &QFutureWatcher<RemoteResult>::finished, this, [this, watcher, request] {
        watcher->deleteLater();
        if (watcher != job_) {
            return;
        }
        job_ = nullptr;
        if (!watcher->isCanceled() && selectedHost() == request.host) {
            present(request, watcher->result());
        }
        updateButtons();
    });
    watcher->setFuture(startRemoteRequest(std::move(request)));
}

void RemoteHostsPanel::cancel() {
    if (confirmation_) {
        confirmation_->reject();
    }
    if (job_) {
        std::exchange(job_, nullptr)->cancel();
        status_->setText(tr("Canceled. If a transfer had started, check both copies."));
        updateButtons();
    }
}

void RemoteHostsPanel::present(const RemoteRequest& request, const RemoteResult& result) {
    if (!result.error.isEmpty()) {
        status_->setText(result.error);
        return;
    }
    switch (request.action) {
    case Action::List:
        showDirectory(request.path, result);
        break;
    case Action::Upload:
        status_->setText(tr("Uploaded %1. Refresh to see the latest files.").arg(QLocale().formattedDataSize(result.transferred)));
        break;
    case Action::Download:
        status_->setText(tr("Downloaded %1.").arg(QLocale().formattedDataSize(result.transferred)));
        emit downloaded();
        break;
    case Action::Run:
        status_->setText(tr("See the Run window for output. Stopping the client may leave the remote script running."));
        emit runRequested(request, result.command);
        break;
    }
}

void RemoteHostsPanel::showDirectory(const QString& path, const RemoteResult& result) {
    directory_ = path;
    location_->setText(path.isEmpty() ? selectedHost().root : childPath(selectedHost().root, path));
    files_->clear();
    for (const auto& entry : result.entries) {
        const auto size = entry.directory ? tr("Folder") : QLocale().formattedDataSize(entry.size);
        const auto modified = QDateTime::fromSecsSinceEpoch(entry.modified).toString("yyyy-MM-dd HH:mm");
        auto* item = new QTreeWidgetItem(files_, {entry.name, size, modified});
        item->setData(0, Qt::UserRole, entry.directory);
    }
    auto message = tr("Python %1 · %2 entries · Hidden files and links are excluded.").arg(result.pythonVersion).arg(result.entries.size());
    if (result.truncated) {
        message += u' ' + tr("Showing a partial listing.");
    }
    status_->setText(message);
}

}  // namespace je
