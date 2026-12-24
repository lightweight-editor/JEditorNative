#include "ui/RemoteInterpretersPage.h"
#include "ui/ItemViewKeys.h"

#include "core/RemoteJobs.h"
#include "ui/UiMetrics.h"
#include "ui/UploadPassword.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

QLabel* note(const QString& text) {
    auto* label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

class HostDialog final : public QDialog {
public:
    /// suggestFolder：遠端資料夾跟著使用者名稱更新（新增 Raspberry Pi 時）。
    /// suggestFolder: the remote folder follows the user name (when adding a Raspberry Pi).
    HostDialog(const RemoteHost& host, QStringList reserved, bool suggestFolder, QWidget* parent)
        : QDialog(parent), project_(host.project), reserved_(std::move(reserved)),
          suggestedRoot_(suggestFolder ? host.root : QString()) {
        setObjectName("remoteHostEditor");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(RemoteInterpretersPage::tr("Remote Interpreter"));
        setMinimumWidth(scaled(420));
        auto* layout = new QVBoxLayout(this);
        form_ = new QFormLayout;
        form_->setRowWrapPolicy(QFormLayout::WrapLongRows);
        layout->addLayout(form_);
        initFields(host);
        help_ = note({});
        layout->addWidget(help_);
        if (suggestFolder) {
            layout->addWidget(note(RemoteInterpretersPage::tr(
                "Turn on SSH on the Pi (Raspberry Pi Imager or raspi-config), add your public key to its "
                "~/.ssh/authorized_keys and connect once from a terminal to accept its host key.")));
        }
        addTestRow(layout);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        ok_ = buttons->button(QDialogButtonBox::Ok);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(kind_, &QComboBox::currentIndexChanged, this, [this] { updateKind(); });
        for (auto* field : {name_, address_, root_, python_}) {
            connect(field, &QLineEdit::textChanged, this, [this] { validate(); });
        }
        connect(address_, &QLineEdit::textChanged, this, &HostDialog::followAddress);
        updateKind();
    }

    ~HostDialog() override {
        // 關掉對話框時一併停止連線測試（工作會結束 ssh）/ Closing the dialog stops the connection test (the job ends ssh).
        if (test_) {
            test_->cancel();
        }
    }

    RemoteHost profile() const {
        RemoteHost host;
        host.project = project_;
        host.kind = kind();
        host.name = name_->text().trimmed();
        host.address = address_->text().trimmed();
        if (host.kind != RemoteHost::Kind::Docker) {
            host.port = port_->value();
        }
        host.root = root_->text().trimmed();
        if (!host.uploadOnly()) {
            host.python = python_->text().trimmed();
        }
        return host;
    }

private:
    RemoteHost::Kind kind() const { return static_cast<RemoteHost::Kind>(kind_->currentData().toInt()); }

    void initKinds(RemoteHost::Kind selected) {
        const auto add = [this](const QString& label, RemoteHost::Kind value) { kind_->addItem(label, static_cast<int>(value)); };
        add(QStringLiteral("SSH"), RemoteHost::Kind::Ssh);
        add(QStringLiteral("Docker"), RemoteHost::Kind::Docker);
        add(RemoteInterpretersPage::tr("%1 (uploads only)").arg(QStringLiteral("SFTP")), RemoteHost::Kind::Sftp);
        add(RemoteInterpretersPage::tr("%1 (uploads only)").arg(QStringLiteral("FTP")), RemoteHost::Kind::Ftp);
        add(RemoteInterpretersPage::tr("%1 (uploads only)").arg(QStringLiteral("FTPS")), RemoteHost::Kind::Ftps);
        kind_->setCurrentIndex(kind_->findData(static_cast<int>(selected)));
    }

    void initFields(const RemoteHost& host) {
        name_ = new QLineEdit(host.name);
        name_->setObjectName("remoteName");
        kind_ = new QComboBox;
        kind_->setObjectName("remoteKind");
        initKinds(host.kind);
        addressLabel_ = new QLabel;
        address_ = new QLineEdit(host.address);
        address_->setObjectName("remoteAddress");
        port_ = new QSpinBox;
        port_->setObjectName("remotePort");
        port_->setRange(1, RemoteHost::kMaxPort);
        port_->setValue(host.port);
        root_ = new QLineEdit(host.root);
        root_->setObjectName("remoteRoot");
        root_->setPlaceholderText("/srv/project");
        python_ = new QLineEdit(host.python);
        python_->setObjectName("remotePython");
        python_->setPlaceholderText("/opt/venv/bin/python3");
        form_->addRow(RemoteInterpretersPage::tr("Name:"), name_);
        form_->addRow(RemoteInterpretersPage::tr("Connection:"), kind_);
        form_->addRow(addressLabel_, address_);
        form_->addRow(RemoteInterpretersPage::tr("Port:"), port_);
        form_->addRow(RemoteInterpretersPage::tr("Remote project folder:"), root_);
        form_->addRow(RemoteInterpretersPage::tr("Python executable:"), python_);
    }

    void addTestRow(QVBoxLayout* layout) {
        auto* row = new QHBoxLayout;
        testButton_ = new QPushButton(RemoteInterpretersPage::tr("Test Connection"));
        testButton_->setObjectName("remoteTest");
        testButton_->setToolTip(RemoteInterpretersPage::tr("Connect once and report the board model, Python and debugpy."));
        row->addWidget(testButton_);
        row->addStretch();
        layout->addLayout(row);
        testResult_ = note({});
        testResult_->setObjectName("remoteTestResult");
        testResult_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(testResult_);
        connect(testButton_, &QPushButton::clicked, this, &HostDialog::testConnection);
    }

    void testConnection() {
        const RemoteHost host = profile();
        if (test_ || !host.valid()) {
            return;
        }
        if (host.needsPassword()) {
            askUploadPassword(this, host, [this, host](const QString& password) { startTest(host, password); });
        } else {
            startTest(host, {});
        }
    }

    void startTest(const RemoteHost& host, const QString& password) {
        test_ = new QFutureWatcher<RemoteResult>(this);
        testButton_->setEnabled(false);
        testResult_->setText(RemoteInterpretersPage::tr("Connecting to %1…").arg(host.destination()));
        connect(test_, &QFutureWatcherBase::finished, this, [this, uploadOnly = host.uploadOnly()] {
            auto* watcher = std::exchange(test_, nullptr);
            watcher->deleteLater();
            const bool answered = !watcher->isCanceled() && watcher->future().resultCount() > 0;
            const RemoteResult result = answered ? watcher->result() : RemoteResult{};
            testResult_->setText(!answered ? RemoteInterpretersPage::tr("The connection test was canceled.")
                                 : !result.error.isEmpty() ? result.error
                                 : uploadOnly ? RemoteInterpretersPage::tr("Connected. The remote project folder is there.")
                                              : probeSummary(result));
            validate();
        });
        RemoteRequest request{host, RemoteRequest::Action::Probe, {}};
        request.password = password;
        test_->setFuture(startRemoteRequest(std::move(request)));
    }

    // 使用者改了帳號而資料夾仍是建議值時，資料夾跟著換 / While the folder is still the suggestion, follow a new user name.
    void followAddress() {
        if (suggestedRoot_.isEmpty() || root_->text().trimmed() != suggestedRoot_) {
            return;
        }
        suggestedRoot_ = defaultRemoteFolder(address_->text().trimmed(), project_);
        root_->setText(suggestedRoot_);
    }

    void updateKind() {
        const RemoteHost::Kind chosen = kind();
        const bool docker = chosen == RemoteHost::Kind::Docker;
        addressLabel_->setText(docker ? RemoteInterpretersPage::tr("Container:") : RemoteInterpretersPage::tr("User and host:"));
        address_->setPlaceholderText(docker ? QStringLiteral("app-1") : QStringLiteral("user@host.example"));
        const bool ftp = chosen == RemoteHost::Kind::Ftp || chosen == RemoteHost::Kind::Ftps;
        // 還是另一種連線的預設值時才換，自己填的不動 / Replace only the other connection's default, never a chosen port.
        if (port_->value() == (ftp ? RemoteHost::kDefaultPort : RemoteHost::kDefaultFtpPort)) {
            port_->setValue(ftp ? RemoteHost::kDefaultFtpPort : RemoteHost::kDefaultPort);
        }
        form_->setRowVisible(port_, !docker);
        form_->setRowVisible(python_, docker || chosen == RemoteHost::Kind::Ssh);
        validate();
    }

    QString kindHelp(RemoteHost::Kind chosen) const {
        switch (chosen) {
        case RemoteHost::Kind::Ssh:
            return RemoteInterpretersPage::tr("SSH requires a known host key and key authentication. SSH config files are ignored.");
        case RemoteHost::Kind::Docker:
            return RemoteInterpretersPage::tr("Start the container in the local default Docker context before connecting.");
        case RemoteHost::Kind::Sftp:
            return RemoteInterpretersPage::tr("The host needs no Python. SFTP requires a known host key and key authentication.");
        case RemoteHost::Kind::Ftp:
            return RemoteInterpretersPage::tr("The host needs no Python. The password is asked every time. FTP encrypts nothing; "
                                              "choose SFTP or FTPS when the server offers it.");
        case RemoteHost::Kind::Ftps:
            return RemoteInterpretersPage::tr("The host needs no Python. The password is asked every time.");
        }
        return {};
    }

    void validate() {
        const auto host = profile();
        const bool duplicate = reserved_.contains(host.name);
        ok_->setEnabled(host.valid() && !duplicate);
        testButton_->setEnabled(host.valid() && !test_);
        if (duplicate) {
            help_->setText(RemoteInterpretersPage::tr("Choose a unique name."));
        } else if (!host.valid()) {
            help_->setText(host.uploadOnly()
                               ? RemoteInterpretersPage::tr("Enter a name, user and host, and the absolute path of the remote folder.")
                               : RemoteInterpretersPage::tr("Enter a name, destination, absolute POSIX folder and Python executable without options."));
        } else {
            help_->setText(kindHelp(host.kind));
        }
    }

    QString project_;
    QStringList reserved_;
    QString suggestedRoot_;
    QFutureWatcher<RemoteResult>* test_ = nullptr;
    QPushButton* testButton_ = nullptr;
    QLabel* testResult_ = nullptr;
    QFormLayout* form_;
    QLineEdit* name_;
    QComboBox* kind_;
    QLabel* addressLabel_;
    QLineEdit* address_;
    QSpinBox* port_;
    QLineEdit* root_;
    QLineEdit* python_;
    QLabel* help_;
    QPushButton* ok_;
};

}  // namespace

RemoteInterpretersPage::RemoteInterpretersPage(const QString& project, QWidget* parent)
    : SettingsPage(parent), project_(project), hosts_(deploymentHosts(project)), profiles_(new QTreeWidget),
      add_(new QPushButton(tr("Add…"))), addPi_(new QPushButton(tr("Add Raspberry Pi…"))), edit_(new QPushButton(tr("Edit…"))),
      remove_(new QPushButton(tr("Remove"))) {
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(note(project.isEmpty() ? tr("Open a project to configure remote interpreters.")
                                             : tr("Remote project folders map to this local folder.")));
    auto* local = new QLineEdit(QDir::toNativeSeparators(project), this);
    local->setReadOnly(true);
    local->setCursorPosition(0);
    local->setVisible(!project.isEmpty());
    layout->addWidget(local);
    profiles_->setRootIsDecorated(false);
    profiles_->setHeaderLabels({tr("Name"), tr("Connection"), tr("Remote project folder"), tr("Python")});
    profiles_->header()->setSectionResizeMode(QHeaderView::Interactive);
    layout->addWidget(profiles_, 1);
    auto* controls = new QHBoxLayout;
    add_->setObjectName("remoteAdd");
    controls->addWidget(add_);
    addPi_->setObjectName("remoteAddPi");
    addPi_->setToolTip(tr("Add an SSH profile with Raspberry Pi defaults: pi@raspberrypi.local, python3."));
    controls->addWidget(addPi_);
    controls->addWidget(edit_);
    controls->addStretch();
    controls->addWidget(remove_);
    layout->addLayout(controls);
    layout->addWidget(note(tr("Use Tools → Remote Hosts to browse, transfer files or run the remote copy of a script. No automatic uploads.")));
    layout->addWidget(note(tr("The remote interpreter must support POSIX dir_fd and O_NOFOLLOW. Use Python 3 on Linux.")));
    layout->addWidget(note(tr("SFTP, FTP and FTPS hosts need no Python and only take uploads, through Tools → Deployment.")));
    connect(add_, &QPushButton::clicked, this, [this] { edit(-1); });
    connect(addPi_, &QPushButton::clicked, this, [this] { edit(-1, true); });
    connect(edit_, &QPushButton::clicked, this, [this] { edit(profiles_->currentIndex().row()); });
    activateOnReturn(profiles_);
    connect(profiles_, &QTreeWidget::itemActivated, this, [this] { edit(profiles_->currentIndex().row()); });
    connect(profiles_, &QTreeWidget::itemSelectionChanged, this, &RemoteInterpretersPage::updateButtons);
    connect(remove_, &QPushButton::clicked, this, [this] {
        const int row = profiles_->currentIndex().row();
        if (row >= 0) {
            hosts_.removeAt(row);
            changed_ = true;
            populate(std::min(row, static_cast<int>(hosts_.size()) - 1));
        }
    });
    populate(0);
}

QString RemoteInterpretersPage::title() const {
    return tr("Remote Interpreters");
}

void RemoteInterpretersPage::apply() {
    if (changed_) {
        saveRemoteHosts(project_, hosts_);
        changed_ = false;
    }
}

void RemoteInterpretersPage::edit(int row, bool raspberryPi) {
    QStringList reserved;
    for (int i = 0; i < hosts_.size(); ++i) {
        if (i != row) {
            reserved.append(hosts_.at(i).name);
        }
    }
    auto host = raspberryPi ? raspberryPiProfile(project_, reserved) : hosts_.value(row);
    host.project = project_;
    auto* dialog = new HostDialog(host, reserved, raspberryPi, this);
    connect(dialog, &QDialog::accepted, this, [this, dialog, row] {
        if (row < 0) {
            hosts_.append(dialog->profile());
        } else {
            hosts_[row] = dialog->profile();
        }
        changed_ = true;
        populate(row < 0 ? static_cast<int>(hosts_.size()) - 1 : row);
    });
    dialog->open();
}

void RemoteInterpretersPage::populate(int row) {
    profiles_->clear();
    for (const auto& host : std::as_const(hosts_)) {
        auto* item = new QTreeWidgetItem(profiles_, {host.name, host.destination(), host.root, host.uploadOnly() ? QString() : host.python});
        for (int column = 0; column < item->columnCount(); ++column) {
            item->setToolTip(column, item->text(column));
        }
    }
    constexpr int kMaxColumnWidth = 300;
    for (int column = 0; column + 1 < profiles_->columnCount(); ++column) {
        profiles_->resizeColumnToContents(column);
        profiles_->setColumnWidth(column, std::min(profiles_->columnWidth(column), scaled(kMaxColumnWidth)));
    }
    profiles_->setCurrentItem(profiles_->topLevelItem(row));
    updateButtons();
}

void RemoteInterpretersPage::updateButtons() {
    add_->setEnabled(!project_.isEmpty() && hosts_.size() < RemoteHost::kMaxProfiles);
    addPi_->setEnabled(add_->isEnabled());
    edit_->setEnabled(profiles_->currentIndex().isValid());
    remove_->setEnabled(edit_->isEnabled());
}

}  // namespace je
