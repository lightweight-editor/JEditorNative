#include "ui/NewProjectDialog.h"

#include "core/ProcessCleanup.h"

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
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kDialogWidth = 640;
constexpr int kProgressHeight = 120;
// 上次選的環境工具 / The environment tool chosen last time.

// 工具需要的程式路徑，當作選項的提示 / The program a tool runs, shown as the choice's tooltip.
QString programOf(EnvironmentTool tool, const EnvironmentPrograms& programs) {
    switch (tool) {
    case EnvironmentTool::Uv:
        return programs.uv;
    case EnvironmentTool::Virtualenv:
        return programs.virtualenv;
    case EnvironmentTool::Conda:
        return programs.conda;
    case EnvironmentTool::Automatic:
    case EnvironmentTool::Venv:
        break;
    }
    return {};
}

}  // namespace

NewProjectDialog::NewProjectDialog(QWidget* parent)
    : QDialog(parent),
      location_(new QLineEdit(this)),
      template_(new QComboBox(this)),
      newEnvironment_(new QRadioButton(tr("New environment (.venv)"), this)),
      environmentTool_(new QComboBox(this)),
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
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->addRow(tr("Location:"), row);
    // 專案類型：Raspberry Pi 範本一律寫出自己的範例檔，不需要 main.py 歡迎腳本的選項
    // The project type: the Raspberry Pi template always writes its own sample files, so the welcome option goes.
    template_->setObjectName("projectTemplate");
    template_->addItem(tr("Pure Python"), static_cast<int>(ProjectTemplate::PurePython));
    template_->addItem(tr("Raspberry Pi (GPIO)"), static_cast<int>(ProjectTemplate::RaspberryPiGpio));
    template_->setItemData(1, tr("main.py with a gpiozero LED and button example, requirements.txt and a README"),
                           Qt::ToolTipRole);
    // 網頁框架範本：最小骨架加上對應的執行設定 / Web framework templates: a minimal skeleton and its run configuration.
    const QString webTip = tr("A minimal project with requirements.txt and a server run configuration");
    for (const auto& [name, kind] : {std::pair{QStringLiteral("Django"), ProjectTemplate::Django},
                                     std::pair{QStringLiteral("Flask"), ProjectTemplate::Flask},
                                     std::pair{QStringLiteral("FastAPI"), ProjectTemplate::FastApi}}) {
        template_->addItem(name, static_cast<int>(kind));
        template_->setItemData(template_->count() - 1, webTip, Qt::ToolTipRole);
    }
    form->addRow(tr("Project type:"), template_);
    connect(template_, &QComboBox::currentIndexChanged, this, [this] {
        welcomeScript_->setVisible(currentTemplate() == ProjectTemplate::PurePython);
    });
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
    fillEnvironmentTools();
    discoverEnvironmentTools();
}

NewProjectDialog::~NewProjectDialog() {
    retireProcess(process_, this);
}

QWidget* NewProjectDialog::createInterpreterBox() {
    auto* box = new QGroupBox(tr("Python interpreter (Pure Python project)"), this);
    auto* existing = new QRadioButton(tr("Existing interpreter"), box);
    newEnvironment_->setChecked(true);
    auto* form = new QFormLayout(box);
    form->addRow(newEnvironment_);
    form->addRow(tr("Environment tool:"), environmentTool_);
    form->addRow(tr("Base interpreter:"), baseInterpreter_);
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
        environmentTool_->setEnabled(!on);
    });
    return box;
}

void NewProjectDialog::fillEnvironmentTools() {
    for (const EnvironmentTool tool : environmentTools()) {
        environmentTool_->addItem(environmentToolName(tool), environmentToolName(tool));
    }
    const QString saved = openSettings()->value(QLatin1StringView(kEnvironmentToolKey)).toString();
    const int index = environmentTool_->findData(environmentToolName(environmentToolFromName(saved)));
    environmentTool_->setCurrentIndex(qMax(0, index));
    updateEnvironmentChoices();
}

// 找工具會碰 PATH 上每個資料夾（可能在網路磁碟上），所以放到工作執行緒
// Looking for the tools touches every folder on PATH, possibly on a network drive, so it runs on a worker.
void NewProjectDialog::discoverEnvironmentTools() {
    auto* watcher = new QFutureWatcher<EnvironmentPrograms>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        programs_ = watcher->result();
        programsFound_ = true;
        updateEnvironmentChoices();
    });
    watcher->setFuture(QtConcurrent::run([environment = QProcessEnvironment::systemEnvironment()] {
        return findEnvironmentPrograms(environment, QString(), [](const QString& path) { return QFileInfo(path).isFile(); });
    }));
}

void NewProjectDialog::updateEnvironmentChoices() {
    auto* model = qobject_cast<QStandardItemModel*>(environmentTool_->model());
    for (int row = 0; row < environmentTool_->count(); ++row) {
        const EnvironmentTool tool = environmentToolFromName(environmentTool_->itemData(row).toString());
        const QString name = environmentToolName(tool);
        const bool available = environmentToolAvailable(tool, programs_);
        QString label = name;
        if (tool == EnvironmentTool::Automatic) {
            label = tr("Automatic (%1)").arg(!programsFound_ ? QStringLiteral("uv / venv")
                                             : programs_.uv.isEmpty() ? QStringLiteral("venv") : QStringLiteral("uv"));
        } else if (!available) {
            label = programsFound_ ? tr("%1 (not found)").arg(name) : tr("%1 (searching…)").arg(name);
        } else if (tool == EnvironmentTool::Virtualenv && programsFound_ && programs_.virtualenv.isEmpty()) {
            label = QStringLiteral("virtualenv (python -m virtualenv)");
        }
        environmentTool_->setItemText(row, label);
        environmentTool_->setItemData(row, QDir::toNativeSeparators(programOf(tool, programs_)), Qt::ToolTipRole);
        if (model != nullptr && model->item(row) != nullptr) {
            model->item(row)->setEnabled(available);
        }
    }
    // 存的選擇找不到工具時退回自動 / Fall back to Automatic when the saved choice's tool is missing.
    if (programsFound_ && !environmentToolAvailable(currentEnvironmentTool(), programs_)) {
        environmentTool_->setCurrentIndex(0);
    }
}

ProjectTemplate NewProjectDialog::currentTemplate() const {
    return static_cast<ProjectTemplate>(template_->currentData().toInt());
}

EnvironmentTool NewProjectDialog::currentEnvironmentTool() const {
    return environmentToolFromName(environmentTool_->currentData().toString());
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
    stepOutput_.clear();
    process_ = new QProcess(this);
    process_->setWorkingDirectory(projectPath_);
    process_->setProcessChannelMode(QProcess::MergedChannels);
    connect(process_, &QProcess::readyRead, this, [this] {
        const QString text = QString::fromLocal8Bit(process_->readAll());
        stepOutput_ += text;
        log(text);
    });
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
        settings->setValue(QLatin1StringView(kEnvironmentToolKey), environmentToolName(currentEnvironmentTool()));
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
    const bool conda = currentEnvironmentTool() == EnvironmentTool::Conda;
    if (base.isEmpty() && !conda) {
        fail(tr("No base interpreter found. Install Python or choose an existing interpreter."));
        return;
    }
    if (!conda || base.isEmpty()) {
        runEnvironmentCommand(base, QString());
        return;
    }
    // conda 自己裝 Python：先問基礎直譯器的版本，讓環境用同一個次版本
    // conda installs its own Python: ask the base interpreter for its version so the environment gets the
    // same minor version.
    runStep(
        {base, QStringLiteral("--version")},
        [this, base] { runEnvironmentCommand(base, pythonVersionForConda(stepOutput_)); },
        tr("Creating the virtual environment failed."));
}

void NewProjectDialog::runEnvironmentCommand(const QString& base, const QString& pythonVersion) {
    const EnvironmentTool tool = currentEnvironmentTool();
    const QString target = QDir(projectPath_).filePath(QStringLiteral(".venv"));
    const QStringList command = environmentCommand({tool, base, target, pythonVersion}, programs_);
    if (command.isEmpty()) {
        fail(tr("%1 was not found.").arg(environmentToolName(tool)));
        return;
    }
    runStep(command, [this, tool, target] {
        // conda 的 python.exe 在環境根目錄：直接記成專案直譯器，不靠 Scripts 的搜尋
        // conda's python.exe sits at the environment root: record it as the project interpreter instead of
        // relying on the Scripts lookup.
        if (tool == EnvironmentTool::Conda) {
            openSettings()->setValue(projectKey(projectPath_, QLatin1StringView(settings_keys::kProjectInterpreter)),
                                     environmentInterpreter(target, tool));
        }
        writeWelcomeScript();
    }, tr("Creating the virtual environment failed."));
}

void NewProjectDialog::writeWelcomeScript() {
    for (const ProjectFile& sample : projectTemplateFiles(currentTemplate(), welcomeScript_->isChecked())) {
        // 範本可能有子資料夾（config/、.run/），QSaveFile 不會自己建 / Templates may have subfolders, which
        // QSaveFile does not create.
        QDir(projectPath_).mkpath(QFileInfo(sample.path).path());
        QSaveFile file(QDir(projectPath_).filePath(sample.path));
        const QByteArray bytes = sample.text.toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            fail(tr("Could not write %1: %2").arg(sample.path, file.errorString()));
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
