#include "ui/InterpreterPage.h"

#include "core/ProcessCleanup.h"
#include "ui/UiMetrics.h"

#include "core/Interpreter.h"
#include "core/Packages.h"
#include "core/Settings.h"
#include "ui/DownloadPythonDialog.h"
#include "ui/PythonDiscovery.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kLogLines = 500;
constexpr int kLogHeight = 120;
}  // namespace

InterpreterPage::InterpreterPage(const QString& projectRoot, const QString& currentInterpreter, QWidget* parent)
    : SettingsPage(parent), projectRoot_(projectRoot), interpreter_(new QComboBox(this)), packages_(new QTreeWidget(this)),
      log_(new QPlainTextEdit(this)) {
    interpreter_->setEditable(true);
    addCandidate(currentInterpreter);
    for (const QString& dir : virtualEnvBinDirs(projectRoot_)) {
        addCandidate(QDir(dir).filePath(executableName(QStringLiteral("python"))));
    }
#ifndef Q_OS_WIN
    addCandidate(QStandardPaths::findExecutable(QStringLiteral("python3")));
#endif
    addCandidate(QStandardPaths::findExecutable(QStringLiteral("python")));
    interpreter_->setCurrentText(QDir::toNativeSeparators(currentInterpreter));
    auto* browse = new QToolButton(this);
    browse->setText(QStringLiteral("…"));
    auto* createVenv = new QPushButton(tr("Create .venv"), this);
    auto* download = new QPushButton(tr("Download Python…"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(interpreter_, 1);
    row->addWidget(browse);
    row->addWidget(createVenv);
    row->addWidget(download);
    connect(download, &QPushButton::clicked, this, &InterpreterPage::downloadPython);
    packages_->setHeaderLabels({tr("Package"), tr("Version")});
    packages_->setRootIsDecorated(false);
    packages_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    QHBoxLayout* actions = createPackageButtons();
    buttons_.append(createVenv);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(kLogLines);
    log_->setMaximumHeight(scaled(kLogHeight));
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    form->addRow(tr("Python interpreter for this project:"), row);
    layout->addLayout(form);
    layout->addWidget(packages_, 1);
    layout->addLayout(actions);
    layout->addWidget(log_);
    connect(browse, &QToolButton::clicked, this, [this] {
#ifdef Q_OS_WIN
        const QString filter = tr("Python (python*.exe)");
#else
        const QString filter = tr("Python (python*)");
#endif
        const QString path = QFileDialog::getOpenFileName(this, tr("Python Interpreter"), projectRoot_, filter);
        if (!path.isEmpty()) {
            addCandidate(path);
            interpreter_->setCurrentText(QDir::toNativeSeparators(path));
            refreshPackages();
        }
    });
    connect(interpreter_, &QComboBox::activated, this, &InterpreterPage::refreshPackages);
    connect(createVenv, &QPushButton::clicked, this, &InterpreterPage::createVirtualEnvironment);
    findLauncherInterpreters();
    refreshPackages();
}

QHBoxLayout* InterpreterPage::createPackageButtons() {
    auto* refresh = new QPushButton(tr("Refresh"), this);
    auto* install = new QPushButton(tr("Install…"), this);
    auto* upgrade = new QPushButton(tr("Upgrade"), this);
    auto* uninstall = new QPushButton(tr("Uninstall"), this);
    auto* actions = new QHBoxLayout;
    for (QPushButton* button : {refresh, install, upgrade, uninstall}) {
        actions->addWidget(button);
    }
    actions->addStretch(1);
    // 套件管理器：自動、pip 或 uv；按「套用」才存，但這一頁的動作立刻照著選擇
    // The package manager: automatic, pip or uv. It is saved on Apply, but this page's actions follow it at once.
    packageTool_ = new QComboBox(this);
    packageTool_->addItem(tr("Automatic"), static_cast<int>(PackageTool::Automatic));
    packageTool_->addItem(QStringLiteral("pip"), static_cast<int>(PackageTool::Pip));
    packageTool_->addItem(QStringLiteral("uv"), static_cast<int>(PackageTool::Uv));
    packageTool_->setCurrentIndex(std::max(0, packageTool_->findData(static_cast<int>(savedPackageTool()))));
    actions->addWidget(new QLabel(tr("Package manager:"), this));
    actions->addWidget(packageTool_);
    connect(packageTool_, &QComboBox::activated, this, &InterpreterPage::refreshPackages);
    connect(refresh, &QPushButton::clicked, this, &InterpreterPage::refreshPackages);
    connect(install, &QPushButton::clicked, this, [this] {
        const QString spec = QInputDialog::getText(this, tr("Install Package"), tr("Package (for example requests or numpy==2.1):")).trimmed();
        if (!spec.isEmpty()) {
            runPackageCommand(QStringList{QStringLiteral("install")} + QProcess::splitCommand(spec), true);
        }
    });
    connect(upgrade, &QPushButton::clicked, this, [this] {
        if (!selectedPackage().isEmpty()) {
            runPackageCommand({QStringLiteral("install"), QStringLiteral("--upgrade"), selectedPackage()}, true);
        }
    });
    connect(uninstall, &QPushButton::clicked, this, [this] {
        const QString package = selectedPackage();
        if (!package.isEmpty()
            && QMessageBox::question(this, tr("Uninstall"), tr("Uninstall %1?").arg(package)) == QMessageBox::Yes) {
            runPackageCommand({QStringLiteral("uninstall"), QStringLiteral("-y"), package}, true);
        }
    });
    buttons_ = {refresh, install, upgrade, uninstall};
    return actions;
}

InterpreterPage::~InterpreterPage() {
    retireProcess(process_, this);
}

QString InterpreterPage::title() const {
    return tr("Python Interpreter");
}

void InterpreterPage::addCandidate(const QString& python) {
    const QString native = QDir::toNativeSeparators(python);
    if (!python.isEmpty() && QFileInfo(python).isFile() && interpreter_->findText(native, Qt::MatchFixedString) < 0) {
        interpreter_->addItem(native);
    }
}

void InterpreterPage::findLauncherInterpreters() {
    // 整個程式共用的搜尋結果：py 啟動器、uv、python.org 的使用者安裝只找一次
    // The program-wide search results: the py launcher, uv and python.org per-user installs are scanned once.
    PythonDiscovery& discovery = PythonDiscovery::instance();
    const auto addAll = [this, &discovery] {
        for (const QString& path : discovery.interpreters()) {
            addCandidate(path);
        }
    };
    addAll();
    connect(&discovery, &PythonDiscovery::updated, this, addAll);
    discovery.ensureScanned();
}

void InterpreterPage::downloadPython() {
    DownloadPythonDialog dialog(this);
    dialog.exec();
    const QString python = dialog.installedInterpreter();
    if (python.isEmpty()) {
        return;
    }
    addCandidate(python);
    interpreter_->setCurrentText(QDir::toNativeSeparators(python));
    refreshPackages();
    // 專案還沒有虛擬環境時，提議用新的 Python 建一個 / Without a project venv yet, offer one built on the new Python.
    const bool hasVenv = QFileInfo::exists(QDir(projectRoot_).filePath(QStringLiteral(".venv")));
    if (!projectRoot_.isEmpty() && !hasVenv
        && QMessageBox::question(this, title(), tr("Create a .venv for this project with the new Python?")) == QMessageBox::Yes) {
        createVirtualEnvironment();
    }
}

QString InterpreterPage::python() const {
    return QDir::fromNativeSeparators(interpreter_->currentText().trimmed());
}

QString InterpreterPage::selectedPackage() const {
    const QTreeWidgetItem* item = packages_->currentItem();
    return item != nullptr ? item->text(0) : QString();
}

void InterpreterPage::setBusy(bool busy) {
    for (QPushButton* button : std::as_const(buttons_)) {
        button->setEnabled(!busy);
    }
}

void InterpreterPage::runCommand(const QStringList& command, const std::function<void(int, const QByteArray&)>& done) {
    if (process_ != nullptr || command.isEmpty()) {
        return;
    }
    log_->appendPlainText(QStringLiteral("> ") + command.join(u' '));
    setBusy(true);
    process_ = new QProcess(this);
    process_->setWorkingDirectory(projectRoot_);
    connect(process_, &QProcess::readyReadStandardError, this,
            [this] { log_->appendPlainText(QString::fromUtf8(process_->readAllStandardError()).trimmed()); });
    connect(process_, &QProcess::finished, this, [this, done](int exitCode) {
        const QByteArray output = process_->readAllStandardOutput();
        process_->deleteLater();
        process_ = nullptr;
        setBusy(false);
        done(exitCode, output);
    });
    connect(process_, &QProcess::errorOccurred, this, [this, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || process_ == nullptr) {
            return;
        }
        // 啟動失敗不會有 finished：要在這裡收尾，否則按鈕一直停用、之後的指令也都不會執行
        // A failed start never emits finished: clean up here, or the buttons stay disabled and every later command is ignored.
        log_->appendPlainText(tr("Could not start: %1").arg(process_->errorString()));
        process_->deleteLater();
        process_ = nullptr;
        setBusy(false);
        done(-1, {});
    });
    process_->start(command.first(), command.mid(1));
}

void InterpreterPage::runPackageCommand(const QStringList& arguments, bool refreshAfter) {
    const QString interpreter = python();
    const QStringList command = packageCommandFor(packageTool(), interpreter, arguments, interpreterHasPip(interpreter),
                                                  PythonDiscovery::instance().tools().uv);
    runCommand(command, [this, refreshAfter](int exitCode, const QByteArray& output) {
        log_->appendPlainText(QString::fromUtf8(output).trimmed());
        log_->appendPlainText(exitCode == 0 ? tr("Done.") : tr("Failed with exit code %1.").arg(exitCode));
        if (refreshAfter && exitCode == 0) {
            refreshPackages();
        }
    });
}

void InterpreterPage::refreshPackages() {
    const QString interpreter = python();
    if (!QFileInfo(interpreter).isFile()) {
        packages_->clear();
        return;
    }
    const QStringList command = packageCommandFor(packageTool(), interpreter, {QStringLiteral("list"), QStringLiteral("--format=json")},
                                                  interpreterHasPip(interpreter), PythonDiscovery::instance().tools().uv);
    runCommand(command, [this](int exitCode, const QByteArray& output) {
        packages_->clear();
        if (exitCode != 0) {
            log_->appendPlainText(tr("Could not list packages (exit code %1).").arg(exitCode));
            return;
        }
        for (const PackageInfo& package : parsePackageList(output)) {
            new QTreeWidgetItem(packages_, {package.name, package.version});
        }
    });
}

void InterpreterPage::createVirtualEnvironment() {
    const QString target = QDir(projectRoot_).filePath(QStringLiteral(".venv"));
    if (QFileInfo::exists(target)) {
        QMessageBox::information(this, title(), tr("%1 already exists.").arg(QDir::toNativeSeparators(target)));
        return;
    }
    // 有 uv 就用 uv（快，且不需要 pip），否則用目前選的 Python 的 venv 模組；選了 pip 時一律用 venv 模組
    // uv when available (fast, needs no pip), otherwise the venv module of the chosen Python; with pip chosen,
    // always the venv module.
    const QString uv = packageTool() == PackageTool::Pip ? QString() : PythonDiscovery::instance().tools().uv;
    const QStringList command = uv.isEmpty() ? QStringList{python(), QStringLiteral("-m"), QStringLiteral("venv"), target}
                                             : QStringList{uv, QStringLiteral("venv"), target, QStringLiteral("--python"), python()};
    runCommand(command, [this, target](int exitCode, const QByteArray& output) {
        log_->appendPlainText(QString::fromUtf8(output).trimmed());
        if (exitCode != 0) {
            log_->appendPlainText(tr("Creating the virtual environment failed."));
            return;
        }
        const QString created = venvPython(target);
        addCandidate(created);
        interpreter_->setCurrentText(QDir::toNativeSeparators(created));
        refreshPackages();
    });
}

PackageTool InterpreterPage::packageTool() const {
    return packageTool_ ? static_cast<PackageTool>(packageTool_->currentData().toInt()) : savedPackageTool();
}

void InterpreterPage::apply() {
    if (packageTool_) {
        savePackageTool(packageTool());
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString chosen = python();
    // 和自動找到的一樣時不寫，專案搬家或重建 .venv 後仍然自動
    // Nothing is written when it matches what is found automatically, so moving the project or
    // recreating .venv keeps working.
    const QString key = projectKey(projectRoot_, QLatin1StringView(settings_keys::kProjectInterpreter));
    if (chosen.isEmpty() || QDir::cleanPath(chosen) == QDir::cleanPath(findPythonInterpreter(projectRoot_))) {
        settings->remove(key);
    } else {
        settings->setValue(key, chosen);
    }
}

}  // namespace je
