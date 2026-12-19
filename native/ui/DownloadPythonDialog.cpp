#include "ui/DownloadPythonDialog.h"

#include "core/ProcessCleanup.h"

#include "ui/PythonDiscovery.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QTemporaryDir>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 620;
constexpr int kDialogHeight = 520;
constexpr int kVersionRole = Qt::UserRole + 1;
constexpr int kMinorRole = Qt::UserRole + 2;

QString locationNote(InstallStrategy strategy) {
    switch (strategy) {
    case InstallStrategy::Uv:
#ifdef Q_OS_WIN
        return DownloadPythonDialog::tr("uv keeps the Python it installs in %APPDATA%\\uv\\python. No administrator rights are needed.");
#else
        return DownloadPythonDialog::tr("uv keeps the Python it installs in ~/.local/share/uv/python. No administrator rights are needed.");
#endif
    case InstallStrategy::Winget:
        return DownloadPythonDialog::tr("The Windows Package Manager installs it for the current user under %LOCALAPPDATA%\\Programs\\Python.");
    case InstallStrategy::PythonOrg:
        break;
    }
    return DownloadPythonDialog::tr("The official python.org installer, checked against its pinned SHA-256, installs it for the current "
                                    "user under %LOCALAPPDATA%\\Programs\\Python without changing PATH.");
}

// 沒有可用的安裝方式時的說明；winget 與 python.org 安裝程式只在 Windows 上有
// What to say when nothing can install Python; winget and the python.org installer exist only on Windows.
QString noInstallerMessage() {
#ifdef Q_OS_WIN
    return DownloadPythonDialog::tr("No way to install this version was found: install uv or winget.");
#else
    return DownloadPythonDialog::tr("No way to install this version was found: install uv, or install Python with the "
                                    "system package manager (for example sudo apt install python3 python3-venv).");
#endif
}

// 主控台輸出裡的進度轉圈與 \r 重畫只留下有內容的行 / Keep only the lines with content from spinners and \r redraws.
QString cleanOutput(const QByteArray& output) {
    QString text = QString::fromLocal8Bit(output);
    text.replace(u'\r', u'\n');
    QStringList kept;
    for (const QString& line : text.split(u'\n')) {
        const QString trimmed = line.trimmed();
        constexpr int kSpinnerLength = 2;
        if (trimmed.size() > kSpinnerLength) {
            kept.append(trimmed);
        }
    }
    return kept.join(u'\n');
}

}  // namespace

DownloadPythonDialog::DownloadPythonDialog(QWidget* parent)
    : QDialog(parent),
      tools_(PythonDiscovery::instance().tools()),
      versions_(new QListWidget(this)),
      strategy_(new QComboBox(this)),
      location_(new QLabel(this)),
      log_(new QPlainTextEdit(this)) {
    setWindowTitle(tr("Download Python"));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    location_->setWordWrap(true);
    log_->setReadOnly(true);
    auto* buttons = new QDialogButtonBox(this);
    install_ = buttons->addButton(tr("Download and Install"), QDialogButtonBox::AcceptRole);
    close_ = buttons->addButton(QDialogButtonBox::Cancel);
    auto* form = new QFormLayout;
    form->addRow(tr("Install with:"), strategy_);
    form->addRow(QString(), location_);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Python version:"), this));
    layout->addWidget(versions_, 1);
    layout->addLayout(form);
    layout->addWidget(log_, 1);
    layout->addWidget(buttons);
    connect(versions_, &QListWidget::currentRowChanged, this, &DownloadPythonDialog::updateStrategies);
    connect(strategy_, &QComboBox::currentIndexChanged, this, [this] {
        location_->setText(strategy_->count() > 0 ? locationNote(static_cast<InstallStrategy>(strategy_->currentData().toInt()))
                                                  : noInstallerMessage());
    });
    connect(install_, &QPushButton::clicked, this, &DownloadPythonDialog::install);
    connect(close_, &QPushButton::clicked, this, [this] {
        if (process_ != nullptr) {
            cancelled_ = true;
            process_->kill();
            return;
        }
        installed_.isEmpty() ? reject() : accept();
    });
    fillVersions(defaultOfferedPythons());
    refreshVersionsFromUv();
}

DownloadPythonDialog::~DownloadPythonDialog() {
    // 版本清單的 uv 程序也可能還在跑；QProcess 的解構會在介面執行緒等它結束，所以一併交給事件迴圈。
    // The uv version listing may still be running too; QProcess's destructor would wait for it on the UI
    // thread, so hand every child process to the event loop.
    const QList<QProcess*> processes = findChildren<QProcess*>(QString(), Qt::FindDirectChildrenOnly);
    for (QProcess* process : processes) {
        retireProcess(process, this);
    }
}

void DownloadPythonDialog::fillVersions(const QList<OfferedPython>& versions) {
    versions_->clear();
    for (const OfferedPython& version : versions) {
        const QString text = version.recommended ? tr("Python %1 (recommended)").arg(version.version)
                                                 : tr("Python %1").arg(version.version);
        auto* item = new QListWidgetItem(text, versions_);
        item->setData(kVersionRole, version.version);
        item->setData(kMinorRole, version.minor);
    }
    versions_->setCurrentRow(0);
}

void DownloadPythonDialog::refreshVersionsFromUv() {
    // uv 知道目前能下載的確切版本；沒有 uv 時沿用內建的清單 / uv knows the exact versions available now; without it the built-in list stays.
    if (tools_.uv.isEmpty()) {
        return;
    }
    auto* process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        const QList<OfferedPython> offered = parseUvDownloads(process->readAllStandardOutput());
        process->deleteLater();
        if (!offered.isEmpty() && process_ == nullptr) {
            fillVersions(offered);
        }
    });
    connect(process, &QProcess::errorOccurred, this, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    process->start(tools_.uv, {QStringLiteral("python"), QStringLiteral("list"), QStringLiteral("--only-downloads"),
                               QStringLiteral("--output-format"), QStringLiteral("json")});
}

std::optional<OfferedPython> DownloadPythonDialog::selectedVersion() const {
    const QListWidgetItem* item = versions_->currentItem();
    if (item == nullptr) {
        return std::nullopt;
    }
    return OfferedPython{item->data(kVersionRole).toString(), item->data(kMinorRole).toInt(), false};
}

void DownloadPythonDialog::updateStrategies() {
    strategy_->clear();
    if (const std::optional<OfferedPython> version = selectedVersion()) {
        for (const InstallStrategy strategy : availableStrategies(tools_, version->minor)) {
            strategy_->addItem(strategyName(strategy), static_cast<int>(strategy));
        }
    }
    install_->setEnabled(strategy_->count() > 0 && process_ == nullptr);
}

void DownloadPythonDialog::setBusy(bool busy) {
    install_->setEnabled(!busy && strategy_->count() > 0);
    versions_->setEnabled(!busy);
    strategy_->setEnabled(!busy);
    close_->setText(busy ? tr("Cancel") : (installed_.isEmpty() ? tr("Cancel") : tr("Close")));
}

void DownloadPythonDialog::log(const QString& text) {
    if (!text.trimmed().isEmpty()) {
        log_->appendPlainText(text.trimmed());
    }
}

void DownloadPythonDialog::install() {
    const std::optional<OfferedPython> version = selectedVersion();
    if (!version || strategy_->count() == 0) {
        return;
    }
    cancelled_ = false;
    runStrategy(static_cast<InstallStrategy>(strategy_->currentData().toInt()), *version);
}

void DownloadPythonDialog::runStep(const QStringList& command, const std::function<void(bool, const QByteArray&)>& done) {
    log(QStringLiteral("> ") + command.join(u' '));
    setBusy(true);
    auto* process = new QProcess(this);
    process_ = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    auto output = std::make_shared<QByteArray>();
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, output] {
        const QByteArray chunk = process->readAllStandardOutput();
        output->append(chunk);
        log(cleanOutput(chunk));
    });
    // 無法啟動時 QProcess 不會發出 finished，兩條路都要結束這一步，否則對話框一直停在忙碌。
    // QProcess emits no finished when it fails to start; both paths must end the step, or the dialog
    // stays busy forever.
    const auto end = [this, process, output, done](bool ok) {
        process->disconnect(this);
        process->deleteLater();
        process_ = nullptr;
        setBusy(false);
        if (cancelled_) {
            log(tr("Cancelled."));
            return;
        }
        done(ok, *output);
    };
    connect(process, &QProcess::finished, this, [end](int exitCode, QProcess::ExitStatus status) {
        end(status == QProcess::NormalExit && exitCode == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, end](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            log(tr("Could not start: %1").arg(process->errorString()));
            end(false);
        }
    });
    if (command.isEmpty()) {
        end(false);
        return;
    }
    process->start(command.first(), command.mid(1));
}

void DownloadPythonDialog::runStrategy(InstallStrategy strategy, const OfferedPython& version) {
    log(tr("Installing Python %1 with %2…").arg(version.version, strategyName(strategy)));
    switch (strategy) {
    case InstallStrategy::Uv:
        installWithUv(version);
        return;
    case InstallStrategy::Winget:
        runStep(wingetInstallCommand(tools_.winget, version.minor), [this, version](bool ok, const QByteArray&) {
            // winget 在已經裝過時也回傳錯誤碼：先找找看再算失敗 / winget also fails when it is already installed: look first.
            Q_UNUSED(ok)
            locateInstalled(InstallStrategy::Winget, version);
        });
        return;
    case InstallStrategy::PythonOrg:
        installFromPythonOrg(version);
        return;
    }
}

void DownloadPythonDialog::installWithUv(const OfferedPython& version) {
    runStep(uvInstallCommand(tools_.uv, version.version), [this, version](bool ok, const QByteArray&) {
        if (!ok) {
            strategyFailed(InstallStrategy::Uv, version, tr("uv could not install it."));
            return;
        }
        locateInstalled(InstallStrategy::Uv, version);
    });
}

void DownloadPythonDialog::installFromPythonOrg(const OfferedPython& version) {
    const PythonRelease* release = pinnedRelease(version.minor);
    download_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/jeditor-python-XXXXXX"));
    if (release == nullptr || !download_->isValid()) {
        strategyFailed(InstallStrategy::PythonOrg, version, tr("No verified python.org installer for this version."));
        return;
    }
    const QString target = download_->filePath(QFileInfo(release->url).fileName());
    log(tr("Downloading %1 (Python %2)…").arg(release->url, release->version));
    runStep(curlDownloadCommand(tools_.curl, *release, target), [this, version, release, target](bool ok, const QByteArray&) {
        QString error;
        if (!ok || !verifyDownload(target, *release, &error)) {
            // 對不上就不執行，連同暫存資料夾一起刪掉 / A mismatch is never run; it is deleted with the temporary folder.
            download_.reset();
            strategyFailed(InstallStrategy::PythonOrg, version,
                           ok ? tr("The download failed verification: %1").arg(error) : tr("The download failed."));
            return;
        }
        log(tr("SHA-256 verified: %1").arg(release->sha256));
        runStep(pythonOrgInstallCommand(target), [this, version](bool, const QByteArray&) {
            download_.reset();
            locateInstalled(InstallStrategy::PythonOrg, version);
        });
    });
}

void DownloadPythonDialog::locateInstalled(InstallStrategy strategy, const OfferedPython& version) {
    if (strategy == InstallStrategy::Uv) {
        runStep(uvInstalledListCommand(tools_.uv), [this, version](bool, const QByteArray& output) {
            for (const InstalledPython& python : parseUvInstalled(output)) {
                const bool exact = python.version == version.version;
                if ((exact || pythonMinorFromVersionText(python.version) == version.minor) && QFileInfo(python.path).isFile()) {
                    succeed(python.path);
                    return;
                }
            }
            strategyFailed(InstallStrategy::Uv, version, tr("uv finished, but the new interpreter was not found."));
        });
        return;
    }
    // winget 與 python.org 都裝到使用者的 Programs\Python\Python3XX / Both install into the user's Programs\Python\Python3XX.
    const QString programs = QDir(QProcessEnvironment::systemEnvironment().value(QStringLiteral("LOCALAPPDATA")))
                                 .filePath(QStringLiteral("Programs/Python"));
    const QString python = QDir(programs).filePath(QStringLiteral("Python3%1/python.exe").arg(version.minor));
    if (QFileInfo(python).isFile()) {
        succeed(QDir::cleanPath(python));
        return;
    }
    strategyFailed(strategy, version, tr("The installer finished, but %1 was not found.").arg(QDir::toNativeSeparators(python)));
}

void DownloadPythonDialog::strategyFailed(InstallStrategy strategy, const OfferedPython& version, const QString& reason) {
    log(reason);
    // 換下一種方式前先問使用者 / Ask before trying the next strategy.
    const QList<InstallStrategy> strategies = availableStrategies(tools_, version.minor);
    const qsizetype index = strategies.indexOf(strategy);
    if (index < 0 || index + 1 >= strategies.size()) {
        log(tr("Python was not installed."));
        return;
    }
    const InstallStrategy next = strategies.at(index + 1);
    const auto answer = QMessageBox::question(this, windowTitle(),
                                              tr("%1\n\nTry installing with %2 instead?").arg(reason, strategyName(next)));
    if (answer == QMessageBox::Yes) {
        strategy_->setCurrentIndex(strategy_->findData(static_cast<int>(next)));
        runStrategy(next, version);
    }
}

void DownloadPythonDialog::succeed(const QString& python) {
    installed_ = python;
    log(tr("Installed: %1").arg(QDir::toNativeSeparators(python)));
    PythonDiscovery::instance().refresh();
    setBusy(false);
    install_->setEnabled(false);
    emit installed(python);
}

}  // namespace je
