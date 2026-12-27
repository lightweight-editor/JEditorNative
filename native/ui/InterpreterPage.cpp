#include "ui/InterpreterPage.h"

#include "core/Interpreter.h"
#include "core/ProcessCleanup.h"
#include "core/Settings.h"
#include "ui/DownloadPythonDialog.h"
#include "ui/Icons.h"
#include "ui/PythonDiscovery.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kLogLines = 500;
constexpr int kLogHeight = 120;
constexpr int kInterpreterColumns = 12;
}  // namespace

InterpreterPage::InterpreterPage(const QString& projectRoot, const QString& currentInterpreter, QWidget* parent)
    : SettingsPage(parent), projectRoot_(projectRoot), interpreter_(new QComboBox(this)), packages_(new QTreeWidget(this)),
      log_(new QPlainTextEdit(this)) {
    interpreter_->setEditable(true);
    interpreter_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    interpreter_->setMinimumContentsLength(kInterpreterColumns);
    interpreter_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    interpreter_->setAccessibleName(tr("Python Interpreter"));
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
    browse->setAccessibleName(tr("Browse…"));
    browse->setToolTip(browse->accessibleName());
    rescan_ = new QToolButton(this);
    rescan_->setObjectName("rescanInterpreters");
    rescan_->setIcon(icon(IconId::Refresh));
    rescan_->setAccessibleName(tr("Rescan Python interpreters"));
    rescan_->setToolTip(rescan_->accessibleName());
    auto* createVenv = new QPushButton(tr("Create .venv"), this);
    auto* download = new QPushButton(tr("Download Python…"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(interpreter_, 1);
    row->addWidget(browse);
    row->addWidget(rescan_);
    row->addWidget(createVenv);
    row->addWidget(download);
    connect(download, &QPushButton::clicked, this, &InterpreterPage::downloadPython);
    packages_->setHeaderLabels({tr("Package"), tr("Version")});
    packages_->setRootIsDecorated(false);
    packages_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    QHBoxLayout* actions = createPackageButtons();
    buttons_.append(createVenv);
    selectors_ = {interpreter_, browse, download, packageTool_};
    connect(interpreter_, &QComboBox::currentTextChanged, this, &InterpreterPage::clearPackages);
    connect(packageTool_, &QComboBox::currentIndexChanged, this, &InterpreterPage::clearPackages);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(kLogLines);
    log_->setMaximumHeight(scaled(kLogHeight));
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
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
    connect(install, &QPushButton::clicked, this, &InterpreterPage::installPackage);
    connect(upgrade, &QPushButton::clicked, this, [this] {
        if (!selectedPackage().isEmpty()) {
            runPackageCommand({QStringLiteral("install"), QStringLiteral("--upgrade"), selectedPackage()}, listed_);
        }
    });
    connect(uninstall, &QPushButton::clicked, this, &InterpreterPage::uninstallPackage);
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
    auto& discovery = PythonDiscovery::instance();
    connect(rescan_, &QToolButton::clicked, this, [this, &discovery] {
        ++candidateRevision_;
        rescan_->setEnabled(false);
        discovery.refresh();
    });
    connect(&discovery, &PythonDiscovery::updated, this, &InterpreterPage::reloadCandidates);
    discovery.ensureScanned();
    const auto chosen = interpreter_->currentText();
    for (const auto& path : discovery.interpreters()) addCandidate(path);
    interpreter_->setCurrentText(chosen);
}

void InterpreterPage::reloadCandidates() {
    QStringList paths;
    for (const auto& dir : virtualEnvBinDirs(projectRoot_)) {
        paths.append(QDir(dir).filePath(executableName(QStringLiteral("python"))));
    }
    for (int i = 0; i < interpreter_->count(); ++i) {
        paths.append(QDir::fromNativeSeparators(interpreter_->itemText(i)));
    }
    paths.append(PythonDiscovery::instance().interpreters());
    const int ticket = ++candidateRevision_;
    const int previousCount = interpreter_->count();
    auto* watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, ticket, watcher, previousCount] {
        watcher->deleteLater();
        if (ticket != candidateRevision_) return;
        auto choices = watcher->result();
        for (int i = previousCount; i < interpreter_->count(); ++i) {
            const auto path = interpreter_->itemText(i);
            if (!choices.contains(path)) choices.append(path);
        }
        replaceCandidates(choices);
        rescan_->setEnabled(true);
    });
    watcher->setFuture(QtConcurrent::run([paths] {
        QStringList found;
        for (const auto& path : paths) {
            const auto native = QDir::toNativeSeparators(path);
            if (!found.contains(native, Qt::CaseInsensitive) && QFileInfo(path).isFile()) found.append(native);
        }
        return found;
    }));
}

void InterpreterPage::replaceCandidates(const QStringList& paths) {
    // 工作樹可能剛新增或移除 .venv。更新選項時不能代替使用者切換直譯器或啟動 pip。
    // A worktree may have gained or lost its .venv. Updating choices must never select an interpreter or start pip.
    if (paths.size() == interpreter_->count()) {
        int i = 0;
        while (i < paths.size() && paths.at(i) == interpreter_->itemText(i)) ++i;
        if (i == paths.size()) return;
    }
    auto* edit = interpreter_->lineEdit();
    const auto text = edit->text();
    const auto cursor = edit->cursorPosition();
    const auto start = edit->selectionStart();
    const auto length = edit->selectionLength();
    const QSignalBlocker blockChoice(interpreter_);
    const QSignalBlocker blockEdit(edit);
    interpreter_->clear();
    interpreter_->addItems(paths);
    interpreter_->setCurrentIndex(interpreter_->findText(text));
    interpreter_->setEditText(text);
    if (start < 0) edit->setCursorPosition(cursor);
    else if (cursor == start) edit->setSelection(start + length, -length);
    else edit->setSelection(start, length);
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

void InterpreterPage::clearPackages() {
    listed_ = {};
    packages_->clear();
    if (!listing_.running()) return;
    // 只停止查詢，不中斷已確認的安裝、解除安裝或虛擬環境建立。
    // Retire only the old listing. Never interrupt a confirmed install, uninstall or environment creation.
    listing_.cancel();
    setBusy(false);
}

void InterpreterPage::setBusy(bool busy) {
    for (auto* control : std::as_const(selectors_)) control->setEnabled(!busy || listing_.running());
    for (QPushButton* button : std::as_const(buttons_)) {
        button->setEnabled(!busy);
    }
}

void InterpreterPage::runCommand(const QStringList& command, const std::function<void(int, const QByteArray&)>& done) {
    if (process_ != nullptr || listing_.running() || command.isEmpty()) {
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

void InterpreterPage::installPackage() {
    const auto expected = listed_.isValid() ? listed_ : packageEnvironment(python());
    if (!checkEnvironment(expected)) return;
    const auto spec = QInputDialog::getText(this, tr("Install Package"), tr("Package (for example requests or numpy==2.1):")).trimmed();
    if (!spec.isEmpty()) {
        runPackageCommand(QStringList{QStringLiteral("install")} + QProcess::splitCommand(spec), expected);
    }
}

void InterpreterPage::uninstallPackage() {
    const auto package = selectedPackage();
    const auto expected = listed_;
    if (package.isEmpty() || !checkEnvironment(expected)) return;
    QMessageBox question(QMessageBox::Question, tr("Uninstall"),
                         tr("Uninstall %1 from %2?").arg(package, QDir::toNativeSeparators(expected.python)),
                         QMessageBox::Yes | QMessageBox::No, this);
    question.setTextFormat(Qt::PlainText);
    question.setDefaultButton(QMessageBox::No);
    if (question.exec() == QMessageBox::Yes && selectedPackage() == package) {
        runPackageCommand({QStringLiteral("uninstall"), QStringLiteral("-y"), package}, expected);
    }
}

bool InterpreterPage::checkEnvironment(const PackageEnvironment& expected) {
    if (expected.isValid() && expected == packageEnvironment(python())) return true;
    clearPackages();
    log_->appendPlainText(tr("The project or Python interpreter changed. Refresh the package list to continue."));
    return false;
}

void InterpreterPage::runPackageCommand(const QStringList& arguments, const PackageEnvironment& expected) {
    if (!checkEnvironment(expected)) return;
    const auto& interpreter = expected.python;
    const QStringList command = packageCommandFor(packageTool(), interpreter, arguments, interpreterHasPip(interpreter),
                                                  PythonDiscovery::instance().tools().uv);
    runCommand(command, [this, expected](int exitCode, const QByteArray& output) {
        log_->appendPlainText(QString::fromUtf8(output).trimmed());
        log_->appendPlainText(exitCode == 0 ? tr("Done.") : tr("Failed with exit code %1.").arg(exitCode));
        if (exitCode == 0 && checkEnvironment(expected)) {
            refreshPackages();
        }
    });
}

void InterpreterPage::refreshPackages() {
    if (process_) return;
    clearPackages();
    listed_ = packageEnvironment(python());
    if (!listed_.isValid()) return;
    const auto& interpreter = listed_.python;
    const QStringList command = packageCommandFor(packageTool(), interpreter, {QStringLiteral("list"), QStringLiteral("--format=json")},
                                                  interpreterHasPip(interpreter), PythonDiscovery::instance().tools().uv);
    log_->appendPlainText(QStringLiteral("> ") + command.join(u' '));
    listing_.start(command, projectRoot_, listed_, [this](const PackageListResult& result) {
        setBusy(false);
        if (!checkEnvironment(listed_)) return;
        if (!result.diagnostics.isEmpty()) log_->appendPlainText(QString::fromUtf8(result.diagnostics).trimmed());
        if (!result.error.isEmpty()) log_->appendPlainText(result.error);
        for (const auto& package : result.packages) {
            new QTreeWidgetItem(packages_, {package.name, package.version});
        }
    });
    setBusy(true);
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
