#include "ui/NewProjectDialog.h"

#include "ui/DownloadPythonDialog.h"
#include "ui/PythonDiscovery.h"

#include "core/Interpreter.h"
#include "core/Packages.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 640;
constexpr int kProgressHeight = 120;
constexpr int kStopWaitMs = 1000;

}  // namespace

NewProjectDialog::NewProjectDialog(QWidget* parent)
    : QDialog(parent),
      location_(new QLineEdit(this)),
      newEnvironment_(new QRadioButton(tr("New environment (.venv)"), this)),
      baseInterpreter_(new QComboBox(this)),
      existingInterpreter_(new QComboBox(this)),
      welcomeScript_(new QCheckBox(tr("Create a main.py welcome script"), this)),
      gitRepository_(new QCheckBox(tr("Create Git repository"), this)),
      progress_(new QPlainTextEdit(this)) {
    setWindowTitle(tr("New Project"));
    resize(scaled(kDialogWidth), sizeHint().height());
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString parentDir = settings->value(QLatin1StringView(settings_keys::kProjectsDirectory),
                                              defaultProjectsDirectory(QDir::homePath())).toString();
    location_->setText(QDir::toNativeSeparators(QDir(parentDir).filePath(suggestProjectName(
        parentDir, [](const QString& path) { return QFileInfo::exists(path); }))));
    auto* browse = new QToolButton(this);
    browse->setText(QStringLiteral("…"));
    connect(browse, &QToolButton::clicked, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(this, tr("Location"), location_->text());
        if (!path.isEmpty()) {
            location_->setText(QDir::toNativeSeparators(path));
        }
    });
    auto* row = new QHBoxLayout;
    row->addWidget(location_, 1);
    row->addWidget(browse);
    auto* form = new QFormLayout;
    form->addRow(tr("Location:"), row);
    welcomeScript_->setChecked(true);
    progress_->setReadOnly(true);
    progress_->setMaximumHeight(scaled(kProgressHeight));
    progress_->hide();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    createButton_ = buttons->addButton(tr("Create"), QDialogButtonBox::AcceptRole);
    connect(createButton_, &QPushButton::clicked, this, &NewProjectDialog::create);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(createInterpreterBox());
    layout->addWidget(welcomeScript_);
    layout->addWidget(gitRepository_);
    layout->addWidget(progress_);
    layout->addWidget(buttons);
    findInterpreters();
}

NewProjectDialog::~NewProjectDialog() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(kStopWaitMs);
    }
}

QWidget* NewProjectDialog::createInterpreterBox() {
    auto* box = new QGroupBox(tr("Python interpreter (Pure Python project)"), this);
    auto* existing = new QRadioButton(tr("Existing interpreter"), box);
    newEnvironment_->setChecked(true);
    const QString uv = PythonDiscovery::instance().tools().uv;
    auto* form = new QFormLayout(box);
    form->addRow(newEnvironment_);
    form->addRow(uv.isEmpty() ? tr("Base interpreter (venv):") : tr("Base interpreter (uv venv):"), baseInterpreter_);
    form->addRow(existing);
    form->addRow(tr("Interpreter:"), existingInterpreter_);
    // 沒有 Python 時直接在這裡下載 / Without any Python, download one right here.
    noPython_ = new QLabel(tr("No Python was found on this computer."), box);
    noPython_->hide();
    auto* download = new QPushButton(tr("Download Python…"), box);
    connect(download, &QPushButton::clicked, this, &NewProjectDialog::downloadPython);
    auto* downloadRow = new QHBoxLayout;
    downloadRow->addWidget(noPython_, 1);
    downloadRow->addWidget(download);
    form->addRow(downloadRow);
    existingInterpreter_->setEditable(true);
    existingInterpreter_->setEnabled(false);
    connect(existing, &QRadioButton::toggled, this, [this](bool on) {
        existingInterpreter_->setEnabled(on);
        baseInterpreter_->setEnabled(!on);
    });
    return box;
}

void NewProjectDialog::addInterpreter(const QString& python) {
    const QString native = QDir::toNativeSeparators(python);
    if (python.isEmpty() || !QFileInfo(python).isFile()) {
        return;
    }
    for (QComboBox* combo : {baseInterpreter_, existingInterpreter_}) {
        if (combo->findText(native, Qt::MatchFixedString) < 0) {
            combo->addItem(native);
        }
    }
}

void NewProjectDialog::findInterpreters() {
    addInterpreter(openSettings()->value(settings_keys::kInterpreter).toString());
    // 整個程式共用的搜尋結果（PATH、py 啟動器、uv、python.org）；完成後若仍沒有，提示下載
    // The program-wide search results (PATH, py launcher, uv, python.org); if there is still none
    // afterwards, offer a download.
    PythonDiscovery& discovery = PythonDiscovery::instance();
    const auto addAll = [this, &discovery] {
        for (const QString& path : discovery.interpreters()) {
            addInterpreter(path);
        }
        noPython_->setVisible(discovery.hasScanned() && baseInterpreter_->count() == 0);
    };
    addAll();
    connect(&discovery, &PythonDiscovery::updated, this, addAll);
    discovery.ensureScanned();
}

void NewProjectDialog::downloadPython() {
    DownloadPythonDialog dialog(this);
    dialog.exec();
    const QString python = dialog.installedInterpreter();
    if (!python.isEmpty()) {
        addInterpreter(python);
        baseInterpreter_->setCurrentText(QDir::toNativeSeparators(python));
        noPython_->hide();
    }
}

void NewProjectDialog::log(const QString& text) {
    progress_->show();
    progress_->appendPlainText(text.trimmed());
}

void NewProjectDialog::fail(const QString& message) {
    log(message);
    createButton_->setEnabled(true);
}

void NewProjectDialog::runStep(const QStringList& command, const std::function<void()>& next, const QString& failure) {
    log(QStringLiteral("> ") + command.join(u' '));
    process_ = new QProcess(this);
    process_->setWorkingDirectory(projectPath_);
    process_->setProcessChannelMode(QProcess::MergedChannels);
    connect(process_, &QProcess::readyRead, this, [this] { log(QString::fromLocal8Bit(process_->readAll())); });
    connect(process_, &QProcess::finished, this, [this, next, failure](int exitCode, QProcess::ExitStatus status) {
        process_->deleteLater();
        process_ = nullptr;
        if (status != QProcess::NormalExit || exitCode != 0) {
            fail(failure);
            return;
        }
        next();
    });
    connect(process_, &QProcess::errorOccurred, this, [this, failure](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process_->deleteLater();
            process_ = nullptr;
            fail(failure);
        }
    });
    process_->start(command.first(), command.mid(1));
}

void NewProjectDialog::create() {
    projectPath_ = QDir::cleanPath(QDir::fromNativeSeparators(location_->text().trimmed()));
    if (projectPath_.isEmpty() || (QFileInfo(projectPath_).isDir() && !QDir(projectPath_).isEmpty())) {
        fail(tr("Choose an empty or new folder for the project."));
        return;
    }
    if (!QDir().mkpath(projectPath_)) {
        fail(tr("Could not create %1.").arg(QDir::toNativeSeparators(projectPath_)));
        return;
    }
    createButton_->setEnabled(false);
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(QLatin1StringView(settings_keys::kProjectsDirectory), QFileInfo(projectPath_).absolutePath());
    if (newEnvironment_->isChecked()) {
        createVirtualEnvironment();
    } else {
        const QString chosen = QDir::fromNativeSeparators(existingInterpreter_->currentText().trimmed());
        if (!chosen.isEmpty()) {
            settings->setValue(projectKey(projectPath_, QLatin1StringView(settings_keys::kProjectInterpreter)), chosen);
        }
        writeWelcomeScript();
    }
}

void NewProjectDialog::createVirtualEnvironment() {
    const QString base = QDir::fromNativeSeparators(baseInterpreter_->currentText().trimmed());
    if (base.isEmpty()) {
        fail(tr("No base interpreter found. Install Python or choose an existing interpreter."));
        return;
    }
    const QString target = QDir(projectPath_).filePath(QStringLiteral(".venv"));
    runStep(venvCommand(base, target, PythonDiscovery::instance().tools().uv), [this] { writeWelcomeScript(); },
            tr("Creating the virtual environment failed."));
}

void NewProjectDialog::writeWelcomeScript() {
    if (welcomeScript_->isChecked()) {
        QSaveFile file(QDir(projectPath_).filePath(QStringLiteral("main.py")));
        const QByteArray bytes = welcomeScript().toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            fail(tr("Could not write main.py: %1").arg(file.errorString()));
            return;
        }
    }
    initGit();
}

void NewProjectDialog::initGit() {
    if (!gitRepository_->isChecked()) {
        finish();
        return;
    }
    runStep({gitExecutable(), QStringLiteral("init")}, [this] { finish(); }, tr("git init failed."));
}

void NewProjectDialog::finish() {
    log(tr("Project created."));
    accept();
}

}  // namespace je
