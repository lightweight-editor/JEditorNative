#include "ui/PythonPackagesPanel.h"

#include "core/Packages.h"
#include "core/ProcessCleanup.h"
#include "ui/ElidingLabel.h"
#include "ui/NotificationCenter.h"
#include "ui/PyPiClient.h"
#include "ui/PythonDiscovery.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

enum Column { kName, kVersion, kLatest };
constexpr int kNameRole = Qt::UserRole + 1;
constexpr int kKeyRole = Qt::UserRole + 2;
// 打字停下這麼久才查 PyPI，不必每個字都開一支 curl / PyPI is queried once typing pauses this long, not per key.
constexpr int kSearchDelayMs = 400;
constexpr int kLogLines = 1000;
constexpr int kListWidth = 280;
constexpr int kDetailsWidth = 380;
constexpr int kIndent = 14;
constexpr double kTitleScale = 1.25;

QString linkHtml(const QString& url, const QString& label) {
    return QStringLiteral("<a href=\"%1\">%2</a>").arg(url.toHtmlEscaped(), label.toHtmlEscaped());
}

}  // namespace

PythonPackagesPanel::PythonPackagesPanel(std::function<QString()> interpreter, const QString& projectRoot, QStringList curlCommand,
                                         QWidget* parent)
    : QWidget(parent), interpreter_(std::move(interpreter)), projectRoot_(projectRoot),
      commandBuilder_([](const QString& python, const QStringList& arguments) {
          return preferredPackageCommand(python, arguments, interpreterHasPip(python), PythonDiscovery::instance().tools().uv);
      }),
      curlCommand_(std::move(curlCommand)), search_(new QLineEdit(this)), searchDelay_(new QTimer(this)),
      status_(new QLabel(this)), list_(new QTreeWidget(this)) {
    list_->setObjectName(QStringLiteral("packageList"));
    list_->setHeaderLabels({tr("Package"), tr("Version"), tr("Latest")});
    list_->setUniformRowHeights(true);
    list_->setIndentation(scaled(kIndent));
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(kName, QHeaderView::Stretch);
    installedGroup_ = new QTreeWidgetItem(list_, {tr("Installed")});
    pypiGroup_ = new QTreeWidgetItem(list_, {QStringLiteral("PyPI")});
    for (QTreeWidgetItem* group : {installedGroup_, pypiGroup_}) {
        group->setFirstColumnSpanned(true);
        group->setFlags(Qt::ItemIsEnabled);
        group->setExpanded(true);
    }
    pypiGroup_->setHidden(true);
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(list_);
    splitter->addWidget(createDetails());
    splitter->setSizes({scaled(kListWidth), scaled(kDetailsWidth)});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    environment_ = new ElidingLabel(this);
    environment_->setObjectName("packageInterpreter");
    environment_->setTextFormat(Qt::PlainText);
    environment_->hide();
    layout->addWidget(environment_);
    layout->addLayout(createToolBar());
    layout->addWidget(splitter, 1);
    searchDelay_->setSingleShot(true);
    searchDelay_->setInterval(kSearchDelayMs);
    const auto lookUp = [this] {
        searchDelay_->stop();
        const QString query = search_->text().trimmed();
        if (isValidPackageName(query)) {
            client_->request(query, PyPiClient::Priority::Interactive);
        }
        addPyPiResult();
    };
    connect(search_, &QLineEdit::textChanged, this, [this] {
        populate();
        searchDelay_->start();
    });
    connect(search_, &QLineEdit::returnPressed, this, lookUp);
    connect(searchDelay_, &QTimer::timeout, this, lookUp);
    connect(list_, &QTreeWidget::currentItemChanged, this, &PythonPackagesPanel::showDetails);
    bindClient();
    showDetails();
}

PythonPackagesPanel::~PythonPackagesPanel() {
    retireProcess(process_, this);
}

QLayout* PythonPackagesPanel::createToolBar() {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    search_->setObjectName(QStringLiteral("packageSearch"));
    search_->setPlaceholderText(tr("Search installed packages and PyPI"));
    search_->setClearButtonEnabled(true);
    refreshButton_ = new QToolButton(this);
    refreshButton_->setText(tr("Refresh"));
    updatesButton_ = new QToolButton(this);
    updatesButton_->setText(tr("Check for Updates"));
    updatesButton_->setObjectName(QStringLiteral("checkPackageUpdates"));
    status_->setObjectName(QStringLiteral("packageStatus"));
    bar->addWidget(search_, 1);
    bar->addWidget(refreshButton_);
    bar->addWidget(updatesButton_);
    bar->addWidget(status_);
    connect(refreshButton_, &QToolButton::clicked, this, &PythonPackagesPanel::refresh);
    connect(updatesButton_, &QToolButton::clicked, this, &PythonPackagesPanel::checkForUpdates);
    return bar;
}

QWidget* PythonPackagesPanel::createDetails() {
    auto* details = new QWidget(this);
    title_ = new QLabel(details);
    QFont titleFont = title_->font();
    titleFont.setBold(true);
    if (titleFont.pointSizeF() > 0) {
        titleFont.setPointSizeF(titleFont.pointSizeF() * kTitleScale);
    }
    title_->setFont(titleFont);
    title_->setTextFormat(Qt::PlainText);
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summary_ = new QLabel(details);
    summary_->setWordWrap(true);
    summary_->setTextFormat(Qt::PlainText);
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    links_ = new QLabel(details);
    links_->setTextFormat(Qt::RichText);
    links_->setOpenExternalLinks(true);
    links_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    versions_ = new QComboBox(details);
    versions_->setObjectName(QStringLiteral("packageVersions"));
    install_ = new QPushButton(tr("Install"), details);
    install_->setObjectName(QStringLiteral("installPackage"));
    upgrade_ = new QPushButton(tr("Upgrade"), details);
    upgrade_->setObjectName(QStringLiteral("upgradePackage"));
    delete_ = new QPushButton(tr("Delete"), details);
    delete_->setObjectName(QStringLiteral("deletePackage"));
    auto* version = new QHBoxLayout;
    version->addWidget(new QLabel(tr("Version:"), details));
    version->addWidget(versions_, 1);
    auto* actions = new QHBoxLayout;
    for (QPushButton* button : {install_, upgrade_, delete_}) {
        actions->addWidget(button);
    }
    actions->addStretch(1);
    log_ = new QPlainTextEdit(details);
    log_->setObjectName(QStringLiteral("packageLog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(kLogLines);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    auto* layout = new QVBoxLayout(details);
    layout->addWidget(title_);
    layout->addWidget(summary_);
    layout->addWidget(links_);
    layout->addLayout(version);
    layout->addLayout(actions);
    layout->addWidget(log_, 1);
    connect(versions_, &QComboBox::currentIndexChanged, this, &PythonPackagesPanel::updateButtons);
    connect(install_, &QPushButton::clicked, this, &PythonPackagesPanel::installChosen);
    connect(upgrade_, &QPushButton::clicked, this, &PythonPackagesPanel::installChosen);
    connect(delete_, &QPushButton::clicked, this, &PythonPackagesPanel::deleteSelected);
    return details;
}

void PythonPackagesPanel::setCommandBuilder(CommandBuilder builder) {
    commandBuilder_ = std::move(builder);
}

void PythonPackagesPanel::bindClient() {
    if (client_) {
        client_->disconnect(this);
        client_->deleteLater();
    }
    client_ = new PyPiClient(projectRoot_, curlCommand_, this);
    connect(client_, &PyPiClient::fetched, this, &PythonPackagesPanel::onFetched);
    connect(client_, &PyPiClient::failed, this, &PythonPackagesPanel::onFailed);
}

void PythonPackagesPanel::syncEnvironment(const QString& projectRoot) {
    if (projectRoot_ != projectRoot) {
        projectRoot_ = projectRoot;
        clearEnvironment();
    } else if (listed_.isValid()) {
        checkEnvironment();
    }
}

void PythonPackagesPanel::clearEnvironment() {
    // 清單可以取消，已確認的套件變更仍在原環境做完。輸出不得混到下一個專案。
    // Retire a listing but let a confirmed change finish in its original environment. Keep its output out of the new project.
    ++revision_;
    if (listing_) {
        retireProcess(std::exchange(process_, nullptr), this);
        listing_ = false;
    }
    listed_ = {};
    environment_->hide();
    environment_->clear();
    environment_->setToolTip({});
    searchDelay_->stop();
    const QSignalBlocker quiet(search_);
    search_->clear();
    bindClient();
    updateChecks_.clear();
    updatesChecked_ = false;
    failedKey_.clear();
    installed_.clear();
    list_->setCurrentItem(nullptr);
    populate();
    showDetails();
    status_->setText(tr("Refresh packages"));
    log_->setPlainText(tr("The project or Python interpreter changed. Refresh the package list to continue."));
}

bool PythonPackagesPanel::checkEnvironment() {
    if (listed_.isValid() && listed_ == packageEnvironment(interpreter_())) return true;
    clearEnvironment();
    return false;
}

void PythonPackagesPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // 第一次打開（狀態列還空著）或直譯器換過才重新列出 / List again on first show (the status is still empty)
    // or when the interpreter changed.
    if (process_ == nullptr && (status_->text().isEmpty() || packageEnvironment(interpreter_()) != listed_)) {
        refresh();
    }
}

void PythonPackagesPanel::refresh() {
    if (process_ && !listing_) return;
    const auto active = packageEnvironment(interpreter_());
    if (listed_.isValid() && listed_ != active) clearEnvironment();
    if (process_) return;
    if (!active.isValid()) {
        installed_.clear();
        populate();
        status_->setText(tr("No Python interpreter is configured for this project."));
        return;
    }
    if (!updateChecks_.isEmpty()) {
        updateChecks_.clear();
        bindClient();
    }
    ++revision_;
    updatesChecked_ = false;
    listed_ = active;
    const auto& python = active.python;
    environment_->setText(tr("Interpreter · %1").arg(QDir::toNativeSeparators(python)));
    environment_->setToolTip(Qt::convertFromPlainText(environment_->text()));
    environment_->show();
    status_->setText(tr("Listing packages…"));
    runCommand(commandBuilder_(python, {QStringLiteral("list"), QStringLiteral("--format=json")}), true,
               [this](int exitCode, const QByteArray& output) {
                   if (!checkEnvironment()) return;
                   installed_ = exitCode == 0 ? parsePackageList(output) : QList<PackageInfo>();
                   status_->setText(exitCode == 0 ? tr("%1 packages").arg(installed_.size())
                                                  : tr("Could not list packages (exit code %1).").arg(exitCode));
                   populate();
               });
}

void PythonPackagesPanel::populate() {
    const QString selected = normalizedPackageName(selectedName());
    {
        const QSignalBlocker blocker(list_);
        const QList<QTreeWidgetItem*> old = installedGroup_->takeChildren();
        qDeleteAll(old);
        const QList<PackageInfo> matches = filterInstalledPackages(installed_, search_->text());
        for (const PackageInfo& package : matches) {
            auto* item = new QTreeWidgetItem(installedGroup_, {package.name, package.version});
            item->setData(kName, kNameRole, package.name);
            item->setToolTip(kName, package.name);
            updateRow(item);
            if (normalizedPackageName(package.name) == selected) {
                list_->setCurrentItem(item);
            }
        }
        installedGroup_->setText(kName, tr("Installed (%1)").arg(matches.size()));
        addPyPiResult();
    }
    if (normalizedPackageName(selectedName()) == selected) {
        updateButtons();
    } else {
        showDetails();
    }
}

void PythonPackagesPanel::addPyPiResult() {
    const QString query = search_->text().trimmed();
    const QString key = normalizedPackageName(query);
    const bool installed = std::any_of(installed_.cbegin(), installed_.cend(),
                                       [&key](const PackageInfo& package) { return normalizedPackageName(package.name) == key; });
    const bool show = isValidPackageName(query) && !installed;
    pypiGroup_->setHidden(!show);
    QTreeWidgetItem* item = pypiGroup_->child(0);
    // 查詢換了就換一列，選取跟著消失；同一個查詢只更新內容 / A new query replaces the row, and its selection goes
    // with it; the same query only updates the row.
    if (item != nullptr && (!show || item->data(kName, kKeyRole).toString() != key)) {
        delete item;
        item = nullptr;
    }
    if (!show) {
        return;
    }
    if (item == nullptr) {
        item = new QTreeWidgetItem(pypiGroup_);
        item->setData(kName, kKeyRole, key);
    }
    if (const auto project = client_->project(key)) {
        item->setText(kName, project->name);
        item->setText(kLatest, project->latest);
        item->setToolTip(kName, project->summary);
        item->setData(kName, kNameRole, project->name);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        return;
    }
    item->setFlags(Qt::ItemIsEnabled);
    if (client_->isMissing(key)) {
        item->setText(kName, tr("No package named %1 on PyPI").arg(query));
    } else {
        item->setText(kName, failedKey_ == key ? tr("PyPI could not be reached") : tr("Searching PyPI…"));
    }
}

void PythonPackagesPanel::updateRow(QTreeWidgetItem* item) {
    const auto project = client_->project(item->data(kName, kNameRole).toString());
    const QString latest = project ? project->latest : QString();
    const auto state = packageUpdate(item->text(kVersion), latest);
    const bool newer = state == PackageUpdate::Available;
    const bool unchecked = updatesChecked_ && state == PackageUpdate::Unknown;
    item->setText(kLatest, unchecked ? QStringLiteral("?") : latest);
    QFont font = item->font(kLatest);
    font.setBold(newer);
    item->setFont(kLatest, font);
    QString hint;
    if (newer) hint = tr("Version %1 is available").arg(latest);
    if (unchecked) hint = tr("The latest version could not be verified.");
    item->setToolTip(kLatest, hint);
}

void PythonPackagesPanel::onFetched(const QString& key) {
    if (failedKey_ == key) {
        failedKey_.clear();
    }
    for (int i = 0; i < installedGroup_->childCount(); ++i) {
        QTreeWidgetItem* item = installedGroup_->child(i);
        if (normalizedPackageName(item->data(kName, kNameRole).toString()) == key) {
            updateRow(item);
        }
    }
    if (key == normalizedPackageName(search_->text())) {
        addPyPiResult();
    }
    if (updateChecks_.remove(key)) {
        reportUpdateProgress();
    }
    if (normalizedPackageName(selectedName()) == key) {
        showDetails();
    }
}

void PythonPackagesPanel::onFailed(const QString& key, const QString& error) {
    if (updateChecks_.remove(key)) reportUpdateProgress();
    if (key != normalizedPackageName(search_->text()) && key != normalizedPackageName(selectedName())) return;
    failedKey_ = key;
    appendLog(error.toUtf8());
    if (key == normalizedPackageName(search_->text())) {
        addPyPiResult();
    }
    if (normalizedPackageName(selectedName()) == key) {
        summary_->setText(error);
    }
}

QString PythonPackagesPanel::selectedName() const {
    const QTreeWidgetItem* item = list_->currentItem();
    return item != nullptr ? item->data(kName, kNameRole).toString() : QString();
}

QString PythonPackagesPanel::installedVersion(const QString& name) const {
    const QString key = normalizedPackageName(name);
    const auto it = std::find_if(installed_.cbegin(), installed_.cend(),
                                 [&key](const PackageInfo& package) { return normalizedPackageName(package.name) == key; });
    return it != installed_.cend() ? it->version : QString();
}

QString PythonPackagesPanel::chosenVersion() const {
    return versions_->currentText();
}

void PythonPackagesPanel::showDetails() {
    const QString name = selectedName();
    const QSignalBlocker blocker(versions_);
    versions_->clear();
    links_->clear();
    if (name.isEmpty()) {
        title_->setText(tr("Select a package"));
        summary_->clear();
        updateButtons();
        return;
    }
    const QString installed = installedVersion(name);
    title_->setText(installed.isEmpty() ? name : name + u' ' + installed);
    const auto project = client_->project(name);
    if (project) {
        summary_->setText(project->summary.isEmpty() ? tr("No description.") : project->summary);
        versions_->addItems(project->versions);
        versions_->setCurrentIndex(std::max(0, static_cast<int>(project->versions.indexOf(project->latest))));
        showLinks(*project);
    } else if (client_->isMissing(name)) {
        summary_->setText(tr("This package is not on PyPI."));
    } else {
        summary_->setText(tr("Loading from PyPI…"));
        client_->request(name, PyPiClient::Priority::Interactive);
    }
    updateButtons();
}

void PythonPackagesPanel::showLinks(const PyPiProject& project) {
    QStringList parts;
    if (!project.homePage.isEmpty()) {
        parts.append(linkHtml(project.homePage, tr("Homepage")));
    }
    if (!project.documentation.isEmpty()) {
        parts.append(linkHtml(project.documentation, tr("Documentation")));
    }
    if (!project.source.isEmpty()) {
        parts.append(linkHtml(project.source, tr("Source")));
    }
    if (!project.requiresPython.isEmpty()) {
        parts.append(tr("Requires Python %1").arg(project.requiresPython).toHtmlEscaped());
    }
    links_->setText(parts.join(QStringLiteral(" · ")));
}

void PythonPackagesPanel::updateButtons() {
    const QString name = selectedName();
    const bool idle = process_ == nullptr && listed_.isValid();
    const QString installed = installedVersion(name);
    const QString chosen = chosenVersion();
    // 選的版本比已安裝的舊就是降級；沒有版本清單時直接 --upgrade
    // A chosen version older than the installed one is a downgrade; without a version list it is --upgrade.
    const int order = chosen.isEmpty() ? 1 : comparePythonVersions(chosen, installed);
    install_->setEnabled(idle && !name.isEmpty() && installed.isEmpty());
    upgrade_->setEnabled(idle && !installed.isEmpty() && order != 0);
    upgrade_->setText(order < 0 ? tr("Downgrade") : tr("Upgrade"));
    delete_->setEnabled(idle && !installed.isEmpty());
    versions_->setEnabled(versions_->count() > 0);
    refreshButton_->setEnabled(!process_);
    updatesButton_->setEnabled(idle && updateChecks_.isEmpty());
}

void PythonPackagesPanel::installChosen() {
    const QString name = selectedName();
    if (name.isEmpty()) {
        return;
    }
    const QString version = chosenVersion();
    QStringList arguments = packageInstallArguments(name, version);
    if (version.isEmpty() && !installedVersion(name).isEmpty()) {
        arguments.insert(1, QStringLiteral("--upgrade"));
    }
    runPackageCommand(arguments);
}

void PythonPackagesPanel::deleteSelected() {
    const QString name = selectedName();
    if (installedVersion(name).isEmpty() || !checkEnvironment()) return;
    const auto revision = revision_;
    QMessageBox question(QMessageBox::Question, tr("Delete Package"),
                         tr("Uninstall %1 from %2?").arg(name, QDir::toNativeSeparators(listed_.python)),
                         QMessageBox::Yes | QMessageBox::No, this);
    question.setTextFormat(Qt::PlainText);
    question.setDefaultButton(QMessageBox::No);
    if (question.exec() == QMessageBox::Yes && revision_ == revision) {
        runPackageCommand(packageUninstallArguments(name));
    }
}

void PythonPackagesPanel::runPackageCommand(const QStringList& arguments) {
    if (process_ || arguments.isEmpty() || !checkEnvironment()) return;
    const auto python = listed_.python;
    runCommand(commandBuilder_(python, arguments), false, [this, arguments, python, revision = revision_](int exitCode, const QByteArray&) {
        const bool current = revision == revision_ && checkEnvironment();
        if (current) log_->appendPlainText(exitCode == 0 ? tr("Done.") : tr("Failed with exit code %1.").arg(exitCode));
        const auto package = arguments.constLast();
        const auto done = arguments.first() == "uninstall" ? tr("Package uninstalled") : tr("Package installed");
        QString content = exitCode == 0 ? package : tr("%1: exit code %2").arg(package).arg(exitCode);
        if (!current) content += u'\n' + tr("Interpreter · %1").arg(QDir::toNativeSeparators(python));
        NotificationCenter::post(this, {.group = QStringLiteral("Python Packages"),
                                        .type = exitCode == 0 ? NotificationType::Information : NotificationType::Error,
                                        .title = exitCode == 0 ? done : tr("Package operation failed"),
                                        .content = content});
        if (current && exitCode == 0) refresh();
    });
}

void PythonPackagesPanel::runCommand(const QStringList& command, bool captureOutput, std::function<void(int, const QByteArray&)> done) {
    if (process_ != nullptr || command.isEmpty()) {
        return;
    }
    log_->appendPlainText(QStringLiteral("> ") + command.join(u' '));
    auto* process = new QProcess(this);
    process_ = process;
    listing_ = captureOutput;
    const int revision = revision_;
    process->setWorkingDirectory(projectRoot_);
    const auto output = std::make_shared<QByteArray>();
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, output, captureOutput, revision] {
        const QByteArray chunk = process->readAllStandardOutput();
        if (captureOutput) {
            output->append(chunk);
        } else if (revision == revision_) {
            appendLog(chunk);
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [this, process, revision] {
        const auto error = process->readAllStandardError();
        if (revision == revision_) appendLog(error);
    });
    const auto finish = [this, process, output, done](int exitCode) {
        output->append(process->readAllStandardOutput());
        process->deleteLater();
        process_ = nullptr;
        listing_ = false;
        updateButtons();
        done(exitCode, *output);
    };
    connect(process, &QProcess::finished, this,
            [finish](int exitCode, QProcess::ExitStatus status) { finish(status == QProcess::NormalExit ? exitCode : -1); });
    connect(process, &QProcess::errorOccurred, this, [this, process, finish, revision](QProcess::ProcessError error) {
        // 啟動失敗不會有 finished，要在這裡收尾 / A failed start never emits finished, so clean up here.
        if (error == QProcess::FailedToStart && process_ == process) {
            if (revision == revision_) log_->appendPlainText(tr("Could not start: %1").arg(process->errorString()));
            finish(-1);
        }
    });
    updateButtons();
    process->start(command.first(), command.mid(1));
}

void PythonPackagesPanel::appendLog(const QByteArray& text) {
    const QString trimmed = QString::fromUtf8(text).trimmed();
    if (!trimmed.isEmpty()) {
        log_->appendPlainText(trimmed);
    }
}

void PythonPackagesPanel::checkForUpdates() {
    if (process_ || !updateChecks_.isEmpty() || !checkEnvironment()) return;
    for (const PackageInfo& package : std::as_const(installed_)) {
        if (isValidPackageName(package.name) && !client_->project(package.name) && !client_->isMissing(package.name)) {
            updateChecks_.insert(normalizedPackageName(package.name));
        }
    }
    // 先記下全部再送出：送出時可能立刻失敗並回報 / Record them all before asking, since a request may fail at once.
    for (const QString& key : QSet<QString>(updateChecks_)) {
        client_->request(key, PyPiClient::Priority::Background);
    }
    reportUpdateProgress();
}

void PythonPackagesPanel::reportUpdateProgress() {
    updatesButton_->setEnabled(!process_ && updateChecks_.isEmpty());
    if (!updateChecks_.isEmpty()) {
        status_->setText(tr("Checking %1 packages for updates…").arg(updateChecks_.size()));
        return;
    }
    if (process_ || !checkEnvironment()) return;
    int updates = 0;
    int unchecked = 0;
    for (const auto& package : std::as_const(installed_)) {
        const auto project = client_->project(package.name);
        const auto result = project ? packageUpdate(package.version, project->latest) : PackageUpdate::Unknown;
        if (result == PackageUpdate::Unknown) ++unchecked;
        if (result == PackageUpdate::Available) ++updates;
    }
    updatesChecked_ = true;
    for (int i = 0; i < installedGroup_->childCount(); ++i) updateRow(installedGroup_->child(i));
    if (unchecked > 0) {
        status_->setText(tr("Updates available: %1 · Unchecked: %2").arg(updates).arg(unchecked));
    } else {
        status_->setText(updates == 0 ? tr("All packages are up to date.") : tr("%1 updates available").arg(updates));
    }
}

}  // namespace je
