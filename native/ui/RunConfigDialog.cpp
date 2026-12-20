#include "ui/RunConfigDialog.h"
#include "core/BeforeLaunch.h"
#include "core/FrameworkRun.h"
#include "ui/RunJobs.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QSet>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kListWidth = 220;
constexpr int kDialogWidth = 820;
constexpr int kDialogHeight = 480;
constexpr int kTaskRows = 5;
constexpr int kCommandDialogWidth = 480;
constexpr int kMaxPort = 65535;
const QString kCycleArrow = QStringLiteral(" → ");

}  // namespace

RunConfigDialog::RunConfigDialog(const QList<RunConfig>& configs, const QString& projectRoot, const QString& selected,
                                 QWidget* parent)
    : QDialog(parent), configs_(configs), projectRoot_(projectRoot), list_(new QListWidget(this)) {
    setWindowTitle(tr("Run/Debug Configurations"));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    auto* buttons = new QHBoxLayout;
    const auto addButton = [this, buttons](const QString& text, const QString& tip, void (RunConfigDialog::*slot)()) {
        auto* button = new QToolButton(this);
        button->setText(text);
        button->setToolTip(tip);
        connect(button, &QToolButton::clicked, this, slot);
        buttons->addWidget(button);
    };
    buttons->addWidget(createAddButton());
    addButton(QStringLiteral("−"), tr("Remove configuration"), &RunConfigDialog::removeConfig);
    addButton(tr("Copy"), tr("Copy configuration"), &RunConfigDialog::copyConfig);
    addButton(tr("Import"), tr("Import run configurations from this project's PyCharm settings (.idea)"),
              &RunConfigDialog::importFromPyCharm);
    buttons->addStretch(1);
    auto* left = new QWidget(this);
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addLayout(buttons);
    leftLayout->addWidget(list_);
    auto* splitter = new QSplitter(this);
    splitter->addWidget(left);
    splitter->addWidget(createForm());
    splitter->setSizes({scaled(kListWidth), scaled(kDialogWidth) - scaled(kListWidth)});
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &RunConfigDialog::acceptIfValid);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(box);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        storeCurrent();
        showConfig(row);
    });
    int row = 0;
    for (qsizetype i = 0; i < configs_.size(); ++i) {
        if (configs_[i].name == selected) {
            row = static_cast<int>(i);
        }
    }
    refreshList(row);
}

QLineEdit* RunConfigDialog::addPathField(QWidget* form, const QString& label, bool directory, QToolButton** button) {
    auto* edit = new QLineEdit(form);
    auto* browse = new QToolButton(form);
    browse->setText(QStringLiteral("…"));
    if (button) {
        *button = browse;
    }
    connect(browse, &QToolButton::clicked, this, [this, edit, directory] {
        const QString start = edit->text().isEmpty() ? projectRoot_ : edit->text();
        const bool folder = directory || (edit == target_ && runKindFromName(kind_->currentData().toString()) == RunConfig::Kind::Sphinx);
        const QString path = folder ? QFileDialog::getExistingDirectory(this, tr("Choose Folder"), start)
                                    : QFileDialog::getOpenFileName(this, tr("Choose File"), start);
        if (!path.isEmpty()) {
            edit->setText(path);
        }
    });
    auto* row = new QHBoxLayout;
    row->addWidget(edit, 1);
    row->addWidget(browse);
    static_cast<QFormLayout*>(form->layout())->addRow(label, row);
    return edit;
}

QWidget* RunConfigDialog::createForm() {
    form_ = new QWidget(this);
    auto* layout = new QFormLayout(form_);
    name_ = new QLineEdit(form_);
    kind_ = new QComboBox(form_);
    kind_->addItem(tr("Script path"), runKindName(RunConfig::Kind::Script));
    kind_->addItem(tr("Module name"), runKindName(RunConfig::Kind::Module));
    kind_->addItem(tr("pytest"), runKindName(RunConfig::Kind::Pytest));
    kind_->addItem(tr("unittest"), runKindName(RunConfig::Kind::Unittest));
    kind_->addItem(tr("doctest"), runKindName(RunConfig::Kind::Doctest));
    kind_->addItem(tr("Python tests (pytest if installed, else unittest)"), runKindName(RunConfig::Kind::Tests));
    kind_->addItem(QStringLiteral("tox"), runKindName(RunConfig::Kind::Tox));
    kind_->addItem(QStringLiteral("Sphinx"), runKindName(RunConfig::Kind::Sphinx));
    kind_->addItem(QStringLiteral("Twisted Trial"), runKindName(RunConfig::Kind::Trial));
    kind_->addItem(QStringLiteral("Nose"), runKindName(RunConfig::Kind::Nose));
    kind_->addItem(tr("Shell script"), runKindName(RunConfig::Kind::Shell));
    layout->addRow(tr("Name:"), name_);
    layout->addRow(tr("Run:"), kind_);
    target_ = addPathField(form_, tr("Target:"), false, &targetBrowse_);
    createFrameworkFields(layout);
    outputDirectory_ = new QLineEdit(form_);
    outputDirectory_->setPlaceholderText(QStringLiteral("docs/_build/html"));
    layout->addRow(tr("Output directory:"), outputDirectory_);
    parameters_ = new QLineEdit(form_);
    layout->addRow(tr("Parameters:"), parameters_);
    environment_ = new QLineEdit(form_);
    environment_->setPlaceholderText(QStringLiteral("NAME=value;OTHER=value"));
    layout->addRow(tr("Environment variables:"), environment_);
    envFile_ = addPathField(form_, tr("Paths to .env file:"), false);
    workingDirectory_ = addPathField(form_, tr("Working directory:"), true);
    workingDirectory_->setPlaceholderText(tr("Project root"));
    interpreter_ = addPathField(form_, tr("Interpreter:"), false);
    interpreterOptions_ = new QLineEdit(form_);
    layout->addRow(tr("Interpreter options:"), interpreterOptions_);
    layout->addRow(tr("Before launch:"), createBeforeLaunch());
    activateToolWindow_ = new QCheckBox(tr("Activate tool window"), form_);
    layout->addRow(QString(), activateToolWindow_);
    connect(kind_, &QComboBox::currentIndexChanged, this, &RunConfigDialog::updateTargetHints);
    updateTargetHints();
    connect(name_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (QListWidgetItem* item = list_->currentItem()) {
            item->setText(text);
        }
    });
    return form_;
}

void RunConfigDialog::updateTargetHints() {
    using Kind = RunConfig::Kind;
    const Kind kind = runKindFromName(kind_->currentData().toString());
    targetBrowse_->setVisible(kind != Kind::Tox && kind != Kind::Module && kind != Kind::FastApi);
    static_cast<QFormLayout*>(form_->layout())->setRowVisible(outputDirectory_, kind == Kind::Sphinx);
    interpreter_->setPlaceholderText(kind == Kind::Shell ? tr("Required: bash, pwsh or another shell executable")
                                                         : tr("Project interpreter"));
    updateFrameworkHints(kind);
    if (isFrameworkKind(kind)) {
        return;
    }
    QString target;
    QString options;
    if (kind == Kind::Shell) {
        target = QStringLiteral("scripts/build.sh");
    } else if (kind == Kind::Tox) {
        target = tr("Environment names, e.g. py311,py312 (blank for defaults)");
        options = QStringLiteral("-- -q");
    } else if (kind == Kind::Sphinx) {
        target = tr("Source directory (default: docs)");
        options = QStringLiteral("-b html");
    } else if (kind == Kind::Trial) {
        target = tr("Test module or package (default: tests)");
        options = QStringLiteral("--reporter=verbose");
    } else if (kind == Kind::Nose) {
        target = tr("Test path or module (blank for discovery)");
        options = QStringLiteral("-v");
    } else if (kind == Kind::Module) {
        target = QStringLiteral("http.server");
    } else if (kind == Kind::Script) {
        target = QStringLiteral("main.py");
    }
    target_->setPlaceholderText(target);
    parameters_->setPlaceholderText(options);
}

void RunConfigDialog::refreshList(int selectRow) {
    current_ = -1;
    const QSignalBlocker blocker(list_);
    list_->clear();
    for (const RunConfig& config : std::as_const(configs_)) {
        list_->addItem(config.name);
    }
    const int row = configs_.isEmpty() ? -1 : std::clamp(selectRow, 0, static_cast<int>(configs_.size()) - 1);
    list_->setCurrentRow(row);
    showConfig(row);
}

void RunConfigDialog::showConfig(int row) {
    current_ = row;
    form_->setEnabled(row >= 0);
    const RunConfig config = row >= 0 ? configs_[row] : RunConfig();
    name_->setText(config.name);
    kind_->setCurrentIndex(kind_->findData(runKindName(config.kind)));
    target_->setText(config.target);
    outputDirectory_->setText(config.outputDirectory);
    parameters_->setText(config.parameters);
    interpreterOptions_->setText(config.interpreterOptions);
    workingDirectory_->setText(config.workingDirectory);
    environment_->setText(config.environment);
    envFile_->setText(config.envFile);
    interpreter_->setText(config.interpreter);
    activateToolWindow_->setChecked(config.activateToolWindow);
    host_->setText(config.host);
    port_->setValue(config.port);
    settingsModule_->setText(config.settingsModule);
    noReload_->setChecked(config.noReload);
    frameworkDebug_->setChecked(config.frameworkDebug);
    currentTasks_ = config.beforeLaunch;
    refreshTasks(0);
}

void RunConfigDialog::storeCurrent() {
    if (current_ < 0 || current_ >= configs_.size()) {
        return;
    }
    RunConfig& config = configs_[current_];
    const QString previousName = config.name;
    config.name = name_->text().trimmed().isEmpty() ? config.name : name_->text().trimmed();
    config.kind = runKindFromName(kind_->currentData().toString());
    config.target = target_->text().trimmed();
    config.outputDirectory = outputDirectory_->text().trimmed();
    config.parameters = parameters_->text();
    config.interpreterOptions = interpreterOptions_->text();
    config.workingDirectory = workingDirectory_->text().trimmed();
    config.environment = environment_->text();
    config.envFile = envFile_->text().trimmed();
    config.interpreter = interpreter_->text().trimmed();
    config.activateToolWindow = activateToolWindow_->isChecked();
    config.host = host_->text().trimmed();
    config.port = port_->value();
    config.settingsModule = settingsModule_->text().trimmed();
    config.noReload = noReload_->isChecked();
    config.frameworkDebug = frameworkDebug_->isChecked();
    config.beforeLaunch = currentTasks_;
    if (config.name != previousName) {
        renameReferences(previousName, config.name);
    }
}

QString RunConfigDialog::uniqueName(const QString& base) const {
    QString name = base;
    for (int suffix = 2;; ++suffix) {
        const bool taken = std::any_of(configs_.cbegin(), configs_.cend(),
                                       [&name](const RunConfig& config) { return config.name == name; });
        if (!taken) {
            return name;
        }
        name = QStringLiteral("%1 (%2)").arg(base).arg(suffix);
    }
}

void RunConfigDialog::addConfig(const RunConfig& base) {
    storeCurrent();
    RunConfig config = base;
    config.name = uniqueName(base.name.isEmpty() ? tr("Unnamed") : base.name);
    configs_.append(config);
    refreshList(static_cast<int>(configs_.size()) - 1);
    name_->setFocus();
    name_->selectAll();
}

void RunConfigDialog::copyConfig() {
    storeCurrent();
    if (current_ < 0) {
        return;
    }
    RunConfig copy = configs_[current_];
    copy.name = uniqueName(copy.name);
    configs_.append(copy);
    refreshList(static_cast<int>(configs_.size()) - 1);
}

void RunConfigDialog::removeConfig() {
    if (current_ < 0) {
        return;
    }
    const int row = current_;
    configs_.removeAt(row);
    refreshList(row);
}

void RunConfigDialog::importFromPyCharm() {
    auto* button = qobject_cast<QToolButton*>(sender());
    auto* job = discoverRunConfigs(this, nullptr, projectRoot_, [this](RunImport result) {
        // 以讀取完成時的表單為準，保留工作進行中輸入的設定。
        // Merge with the current form so changes made during discovery are retained.
        storeCurrent();
        QSet<QString> names;
        for (const auto& existing : std::as_const(configs_)) {
            names.insert(existing.name);
        }
        int added = 0;
        for (auto& config : result.items) {
            if (!names.contains(config.name)) {
                configs_.append(std::move(config));
                ++added;
            }
        }
        if (added > 0) {
            refreshList(static_cast<int>(configs_.size()) - 1);
        }
        auto message = tr("Imported %n configuration(s) from PyCharm.", nullptr, added);
        if (result.limited) {
            message += u'\n' + tr("Some configurations could not be read or exceeded the import limit.");
        }
        auto* notice = new QMessageBox(QMessageBox::Information, tr("Import"), message, QMessageBox::Ok, this);
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->open();
    });
    if (button) {
        button->setEnabled(false);
        connect(job, &QObject::destroyed, button, [button] { button->setEnabled(true); });
    }
}

void RunConfigDialog::setSuggestions(const QList<RunConfig>& suggestions) {
    suggestions_ = suggestions;
}

QToolButton* RunConfigDialog::createAddButton() {
    // 像 PyCharm 的「+」：先列專案裡偵測到的框架，再列可新增的種類。
    // Like PyCharm's "+": the frameworks detected in the project first, then the kinds that can be added.
    auto* add = new QToolButton(this);
    add->setText(QStringLiteral("+"));
    add->setToolTip(tr("Add configuration"));
    auto* menu = new QMenu(add);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] { fillAddMenu(menu); });
    add->setMenu(menu);
    add->setPopupMode(QToolButton::InstantPopup);
    return add;
}

void RunConfigDialog::fillAddMenu(QMenu* menu) {
    menu->clear();
    if (!suggestions_.isEmpty()) {
        menu->addSection(tr("Detected in this project"));
        for (const RunConfig& suggestion : std::as_const(suggestions_)) {
            menu->addAction(suggestion.name, this, [this, suggestion] { addConfig(suggestion); });
        }
        menu->addSeparator();
    }
    menu->addAction(tr("Python"), this, [this] { addConfig(); });
    using Kind = RunConfig::Kind;
    const std::pair<QString, Kind> kinds[] = {
        {tr("Django Server"), Kind::DjangoServer},
        {tr("Django manage.py Task"), Kind::DjangoManage},
        {tr("Flask Server"), Kind::Flask},
        {QStringLiteral("FastAPI"), Kind::FastApi},
    };
    for (const auto& entry : kinds) {
        const Kind kind = entry.second;
        menu->addAction(entry.first, this, [this, kind] { addConfig(frameworkTemplate(kind)); });
    }
}

void RunConfigDialog::createFrameworkFields(QFormLayout* layout) {
    kind_->addItem(tr("Django server"), runKindName(RunConfig::Kind::DjangoServer));
    kind_->addItem(tr("Django manage.py task"), runKindName(RunConfig::Kind::DjangoManage));
    kind_->addItem(tr("Flask server"), runKindName(RunConfig::Kind::Flask));
    kind_->addItem(tr("FastAPI (uvicorn)"), runKindName(RunConfig::Kind::FastApi));
    host_ = new QLineEdit(form_);
    host_->setPlaceholderText(QStringLiteral("127.0.0.1"));
    layout->addRow(tr("Host:"), host_);
    port_ = new QSpinBox(form_);
    port_->setRange(0, kMaxPort);
    layout->addRow(tr("Port:"), port_);
    settingsModule_ = new QLineEdit(form_);
    settingsModule_->setPlaceholderText(QStringLiteral("mysite.settings"));
    layout->addRow(tr("Settings module:"), settingsModule_);
    noReload_ = new QCheckBox(tr("No reload"), form_);
    noReload_->setToolTip(tr("Do not restart the server when files change. Debugging always turns reloading off."));
    layout->addRow(QString(), noReload_);
    frameworkDebug_ = new QCheckBox(tr("Debug mode (--debug)"), form_);
    layout->addRow(QString(), frameworkDebug_);
}

void RunConfigDialog::updateFrameworkHints(RunConfig::Kind kind) {
    using Kind = RunConfig::Kind;
    auto* layout = static_cast<QFormLayout*>(form_->layout());
    const bool server = isServerKind(kind);
    layout->setRowVisible(host_, server);
    layout->setRowVisible(port_, server);
    layout->setRowVisible(settingsModule_, kind == Kind::DjangoServer || kind == Kind::DjangoManage);
    layout->setRowVisible(noReload_, server);
    layout->setRowVisible(frameworkDebug_, kind == Kind::Flask);
    if (!isFrameworkKind(kind)) {
        return;
    }
    RunConfig defaults;
    defaults.kind = kind;
    port_->setSpecialValueText(tr("Default (%1)").arg(frameworkPort(defaults)));
    QString target = QStringLiteral("manage.py");
    QString options;
    if (kind == Kind::DjangoManage) {
        options = tr("Task and arguments, e.g. migrate --plan");
    } else if (kind == Kind::Flask) {
        target = tr("App module or file, e.g. app or app.py (blank: Flask finds it)");
    } else if (kind == Kind::FastApi) {
        target = QStringLiteral("main:app");
        options = QStringLiteral("--log-level debug");
    }
    target_->setPlaceholderText(target);
    parameters_->setPlaceholderText(options);
}

QString RunConfigDialog::selectedName() const {
    return current_ >= 0 && current_ < configs_.size() ? configs_[current_].name : QString();
}

void RunConfigDialog::acceptIfValid() {
    storeCurrent();
    // 互相等待的設定永遠跑不起來，存檔前就擋下 / Configurations waiting on each other could never start.
    if (const QStringList cycle = beforeLaunchCycle(configs_); !cycle.isEmpty()) {
        QMessageBox::warning(this, tr("Before Launch"),
                             tr("These configurations run each other before launch: %1").arg(cycle.join(kCycleArrow)));
        return;
    }
    accept();
}

QWidget* RunConfigDialog::createBeforeLaunch() {
    // 像 PyCharm 的 Before launch：清單加上新增選單、移除與上下移動。
    // Like PyCharm's Before launch: a list with an add menu, remove, and move up and down.
    auto* box = new QWidget(form_);
    tasks_ = new QListWidget(box);
    tasks_->setMaximumHeight(uiUnit() * kTaskRows);
    auto* buttons = new QVBoxLayout;
    const auto addButton = [box, buttons](const QString& text, const QString& tip) {
        auto* button = new QToolButton(box);
        button->setText(text);
        button->setToolTip(tip);
        buttons->addWidget(button);
        return button;
    };
    auto* add = addButton(QStringLiteral("+"), tr("Add a task"));
    auto* menu = new QMenu(add);
    menu->addAction(tr("Run Another Configuration…"), this, &RunConfigDialog::addRunTask);
    menu->addAction(tr("Run External Command…"), this, &RunConfigDialog::addCommandTask);
    add->setMenu(menu);
    add->setPopupMode(QToolButton::InstantPopup);
    connect(addButton(QStringLiteral("−"), tr("Remove task")), &QToolButton::clicked, this, &RunConfigDialog::removeTask);
    connect(addButton(QStringLiteral("↑"), tr("Move up")), &QToolButton::clicked, this, [this] { moveTask(-1); });
    connect(addButton(QStringLiteral("↓"), tr("Move down")), &QToolButton::clicked, this, [this] { moveTask(1); });
    buttons->addStretch(1);
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(tasks_, 1);
    row->addLayout(buttons);
    connect(tasks_, &QListWidget::itemActivated, this, &RunConfigDialog::editTask);
    return box;
}

void RunConfigDialog::refreshTasks(int selectRow) {
    tasks_->clear();
    for (const BeforeLaunchTask& task : std::as_const(currentTasks_)) {
        tasks_->addItem(describeBeforeLaunchTask(task));
    }
    if (!currentTasks_.isEmpty()) {
        tasks_->setCurrentRow(std::clamp(selectRow, 0, static_cast<int>(currentTasks_.size()) - 1));
    }
}

QStringList RunConfigDialog::cycleWith(const QList<BeforeLaunchTask>& tasks) const {
    QList<RunConfig> configs = configs_;
    if (current_ >= 0 && current_ < configs.size()) {
        const QString name = name_->text().trimmed();
        if (!name.isEmpty()) {
            configs[current_].name = name;
        }
        configs[current_].beforeLaunch = tasks;
    }
    return beforeLaunchCycle(configs);
}

bool RunConfigDialog::chooseConfiguration(BeforeLaunchTask& task) {
    const QString self = name_->text().trimmed();
    QStringList names;
    for (qsizetype i = 0; i < configs_.size(); ++i) {
        if (i != current_ && configs_.at(i).name != self) {
            names.append(configs_.at(i).name);
        }
    }
    if (names.isEmpty()) {
        QMessageBox::information(this, tr("Before Launch"), tr("There is no other run configuration to run first."));
        return false;
    }
    bool chosen = false;
    const QString name = QInputDialog::getItem(this, tr("Run Another Configuration"), tr("Configuration:"), names,
                                               std::max(0, static_cast<int>(names.indexOf(task.configuration))), false, &chosen);
    if (!chosen || name.isEmpty()) {
        return false;
    }
    task.kind = BeforeLaunchTask::Kind::RunConfiguration;
    task.configuration = name;
    return true;
}

bool RunConfigDialog::editCommand(BeforeLaunchTask& task) {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Run External Command"));
    auto* form = new QFormLayout(&dialog);
    auto* name = new QLineEdit(task.name, &dialog);
    name->setPlaceholderText(tr("Optional"));
    auto* program = new QLineEdit(task.program, &dialog);
    program->setPlaceholderText(QStringLiteral("ruff"));
    auto* browse = new QToolButton(&dialog);
    browse->setText(QStringLiteral("…"));
    connect(browse, &QToolButton::clicked, &dialog, [this, &dialog, program] {
        const QString start = program->text().isEmpty() ? projectRoot_ : QFileInfo(program->text()).absolutePath();
        const QString path = QFileDialog::getOpenFileName(&dialog, tr("Choose Program"), start);
        if (!path.isEmpty()) {
            program->setText(QDir::toNativeSeparators(path));
        }
    });
    auto* programRow = new QHBoxLayout;
    programRow->addWidget(program, 1);
    programRow->addWidget(browse);
    auto* arguments = new QLineEdit(task.arguments, &dialog);
    arguments->setPlaceholderText(QStringLiteral("check src"));
    auto* folder = new QLineEdit(task.workingDirectory, &dialog);
    folder->setPlaceholderText(tr("Project root"));
    form->addRow(tr("Name:"), name);
    form->addRow(tr("Program:"), programRow);
    form->addRow(tr("Arguments:"), arguments);
    form->addRow(tr("Working directory:"), folder);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    dialog.resize(scaled(kCommandDialogWidth), dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted || program->text().trimmed().isEmpty()) {
        return false;
    }
    task.kind = BeforeLaunchTask::Kind::ExternalCommand;
    task.name = name->text().trimmed();
    task.program = program->text().trimmed();
    task.arguments = arguments->text();
    task.workingDirectory = folder->text().trimmed();
    return true;
}

void RunConfigDialog::addRunTask() {
    BeforeLaunchTask task;
    if (!chooseConfiguration(task)) {
        return;
    }
    QList<BeforeLaunchTask> tasks = currentTasks_;
    tasks.append(task);
    if (const QStringList cycle = cycleWith(tasks); !cycle.isEmpty()) {
        QMessageBox::warning(this, tr("Before Launch"),
                             tr("These configurations would run each other before launch: %1").arg(cycle.join(kCycleArrow)));
        return;
    }
    currentTasks_ = std::move(tasks);
    refreshTasks(static_cast<int>(currentTasks_.size()) - 1);
}

void RunConfigDialog::addCommandTask() {
    BeforeLaunchTask task;
    if (editCommand(task)) {
        currentTasks_.append(task);
        refreshTasks(static_cast<int>(currentTasks_.size()) - 1);
    }
}

void RunConfigDialog::editTask() {
    const int row = tasks_->currentRow();
    if (row < 0 || row >= currentTasks_.size()) {
        return;
    }
    BeforeLaunchTask task = currentTasks_[row];
    const bool command = task.kind == BeforeLaunchTask::Kind::ExternalCommand;
    if (!(command ? editCommand(task) : chooseConfiguration(task))) {
        return;
    }
    QList<BeforeLaunchTask> tasks = currentTasks_;
    tasks[row] = task;
    if (const QStringList cycle = cycleWith(tasks); !cycle.isEmpty()) {
        QMessageBox::warning(this, tr("Before Launch"),
                             tr("These configurations would run each other before launch: %1").arg(cycle.join(kCycleArrow)));
        return;
    }
    currentTasks_ = std::move(tasks);
    refreshTasks(row);
}

void RunConfigDialog::removeTask() {
    const int row = tasks_->currentRow();
    if (row >= 0 && row < currentTasks_.size()) {
        currentTasks_.removeAt(row);
        refreshTasks(row);
    }
}

void RunConfigDialog::moveTask(int offset) {
    const int row = tasks_->currentRow();
    const int target = row + offset;
    if (row < 0 || target < 0 || target >= currentTasks_.size()) {
        return;
    }
    currentTasks_.swapItemsAt(row, target);
    refreshTasks(target);
}

void RunConfigDialog::renameReferences(const QString& from, const QString& to) {
    // 改名後其他設定的「先跑這個設定」仍指向它，和 PyCharm 一樣。
    // After a rename, other configurations' "run this first" tasks still point at it, as in PyCharm.
    for (RunConfig& config : configs_) {
        for (BeforeLaunchTask& task : config.beforeLaunch) {
            if (task.kind == BeforeLaunchTask::Kind::RunConfiguration && task.configuration == from) {
                task.configuration = to;
            }
        }
    }
}

}  // namespace je
