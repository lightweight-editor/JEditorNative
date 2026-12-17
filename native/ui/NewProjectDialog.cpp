#include "ui/NewProjectDialog.h"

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
    const QString uv = QStandardPaths::findExecutable(QStringLiteral("uv"));
    auto* form = new QFormLayout(box);
    form->addRow(newEnvironment_);
    form->addRow(uv.isEmpty() ? tr("Base interpreter (venv):") : tr("Base interpreter (uv venv):"), baseInterpreter_);
    form->addRow(existing);
    form->addRow(tr("Interpreter:"), existingInterpreter_);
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
    addInterpreter(QStandardPaths::findExecutable(QStringLiteral("python")));
    addInterpreter(openSettings()->value(settings_keys::kInterpreter).toString());
    // Windows 的 py 啟動器列出所有安裝的 Python；非同步，找到就加進清單
    // The Windows py launcher lists every installed Python; asynchronous, added as they are found.
    const QString launcher = QStandardPaths::findExecutable(QStringLiteral("py"));
    if (launcher.isEmpty()) {
        return;
    }
    auto* probe = new QProcess(this);
    connect(probe, &QProcess::finished, this, [this, probe] {
        for (const QString& path : parsePyLauncherList(QString::fromLocal8Bit(probe->readAllStandardOutput()))) {
            addInterpreter(path);
        }
        probe->deleteLater();
    });
    probe->start(launcher, {QStringLiteral("-0p")});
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
    runStep(venvCommand(base, target, QStandardPaths::findExecutable(QStringLiteral("uv"))), [this] { writeWelcomeScript(); },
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
