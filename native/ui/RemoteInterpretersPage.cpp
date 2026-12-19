#include "ui/RemoteInterpretersPage.h"
#include "ui/ItemViewKeys.h"

#include "core/RemoteJobs.h"
#include "ui/UiMetrics.h"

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
        host.kind = kind_->currentIndex() == 0 ? RemoteHost::Kind::Ssh : RemoteHost::Kind::Docker;
        host.name = name_->text().trimmed();
        host.address = address_->text().trimmed();
        if (host.kind == RemoteHost::Kind::Ssh) {
            host.port = port_->value();
        }
        host.root = root_->text().trimmed();
        host.python = python_->text().trimmed();
        return host;
    }

private:
    void initFields(const RemoteHost& host) {
        name_ = new QLineEdit(host.name);
        name_->setObjectName("remoteName");
        kind_ = new QComboBox;
        kind_->setObjectName("remoteKind");
        kind_->addItems({"SSH", "Docker"});
        kind_->setCurrentIndex(host.kind == RemoteHost::Kind::Ssh ? 0 : 1);
        addressLabel_ = new QLabel;
        address_ = new QLineEdit(host.address);
        address_->setObjectName("remoteAddress");
        port_ = new QSpinBox;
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
        if (test_ || !profile().valid()) {
            return;
        }
        test_ = new QFutureWatcher<RemoteResult>(this);
        testButton_->setEnabled(false);
        testResult_->setText(RemoteInterpretersPage::tr("Connecting to %1…").arg(profile().destination()));
        connect(test_, &QFutureWatcherBase::finished, this, [this] {
            auto* watcher = std::exchange(test_, nullptr);
            watcher->deleteLater();
            const bool answered = !watcher->isCanceled() && watcher->future().resultCount() > 0;
            const RemoteResult result = answered ? watcher->result() : RemoteResult{};
            testResult_->setText(!answered ? RemoteInterpretersPage::tr("The connection test was canceled.")
                                 : result.error.isEmpty() ? probeSummary(result)
                                                          : result.error);
            validate();
        });
        test_->setFuture(startRemoteRequest({profile(), RemoteRequest::Action::Probe, {}}));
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
        const bool ssh = kind_->currentIndex() == 0;
        addressLabel_->setText(ssh ? RemoteInterpretersPage::tr("User and host:") : RemoteInterpretersPage::tr("Container:"));
        address_->setPlaceholderText(ssh ? QStringLiteral("user@host.example") : QStringLiteral("app-1"));
        form_->setRowVisible(port_, ssh);
        validate();
    }

    void validate() {
        const auto host = profile();
        const bool duplicate = reserved_.contains(host.name);
        ok_->setEnabled(host.valid() && !duplicate);
        testButton_->setEnabled(host.valid() && !test_);
        if (duplicate) {
            help_->setText(RemoteInterpretersPage::tr("Choose a unique name."));
        } else if (!host.valid()) {
            help_->setText(RemoteInterpretersPage::tr("Enter a name, destination, absolute POSIX folder and Python executable without options."));
        } else if (host.kind == RemoteHost::Kind::Ssh) {
            help_->setText(RemoteInterpretersPage::tr("SSH requires a known host key and key authentication. SSH config files are ignored."));
        } else {
            help_->setText(RemoteInterpretersPage::tr("Start the container in the local default Docker context before connecting."));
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
    : SettingsPage(parent), project_(project), hosts_(remoteHosts(project)), profiles_(new QTreeWidget),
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
        auto* item = new QTreeWidgetItem(profiles_, {host.name, host.destination(), host.root, host.python});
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
