#include "ui/RunConfigDialog.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kListWidth = 220;
constexpr int kDialogWidth = 820;
constexpr int kDialogHeight = 480;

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
    addButton(QStringLiteral("+"), tr("Add configuration"), &RunConfigDialog::addConfig);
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
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        storeCurrent();
        accept();
    });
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

QLineEdit* RunConfigDialog::addPathField(QWidget* form, const QString& label, bool directory) {
    auto* edit = new QLineEdit(form);
    auto* browse = new QToolButton(form);
    browse->setText(QStringLiteral("…"));
    connect(browse, &QToolButton::clicked, this, [this, edit, directory] {
        const QString start = edit->text().isEmpty() ? projectRoot_ : edit->text();
        const QString path = directory ? QFileDialog::getExistingDirectory(this, tr("Choose Folder"), start)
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
    layout->addRow(tr("Name:"), name_);
    layout->addRow(tr("Run:"), kind_);
    target_ = addPathField(form_, tr("Script / module / tests:"), false);
    parameters_ = new QLineEdit(form_);
    layout->addRow(tr("Parameters:"), parameters_);
    environment_ = new QLineEdit(form_);
    environment_->setPlaceholderText(QStringLiteral("NAME=value;OTHER=value"));
    layout->addRow(tr("Environment variables:"), environment_);
    envFile_ = addPathField(form_, tr("Paths to .env file:"), false);
    workingDirectory_ = addPathField(form_, tr("Working directory:"), true);
    workingDirectory_->setPlaceholderText(tr("Project root"));
    interpreter_ = addPathField(form_, tr("Python interpreter:"), false);
    interpreter_->setPlaceholderText(tr("Project interpreter"));
    interpreterOptions_ = new QLineEdit(form_);
    layout->addRow(tr("Interpreter options:"), interpreterOptions_);
    connect(name_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (QListWidgetItem* item = list_->currentItem()) {
            item->setText(text);
        }
    });
    return form_;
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
    parameters_->setText(config.parameters);
    interpreterOptions_->setText(config.interpreterOptions);
    workingDirectory_->setText(config.workingDirectory);
    environment_->setText(config.environment);
    envFile_->setText(config.envFile);
    interpreter_->setText(config.interpreter);
}

void RunConfigDialog::storeCurrent() {
    if (current_ < 0 || current_ >= configs_.size()) {
        return;
    }
    RunConfig& config = configs_[current_];
    config.name = name_->text().trimmed().isEmpty() ? config.name : name_->text().trimmed();
    config.kind = runKindFromName(kind_->currentData().toString());
    config.target = target_->text().trimmed();
    config.parameters = parameters_->text();
    config.interpreterOptions = interpreterOptions_->text();
    config.workingDirectory = workingDirectory_->text().trimmed();
    config.environment = environment_->text();
    config.envFile = envFile_->text().trimmed();
    config.interpreter = interpreter_->text().trimmed();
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

void RunConfigDialog::addConfig() {
    storeCurrent();
    RunConfig config;
    config.name = uniqueName(tr("Unnamed"));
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
    storeCurrent();
    int added = 0;
    for (const RunConfig& config : importPyCharmRunConfigs(projectRoot_)) {
        const bool exists = std::any_of(configs_.cbegin(), configs_.cend(),
                                        [&config](const RunConfig& existing) { return existing.name == config.name; });
        if (!exists) {
            configs_.append(config);
            ++added;
        }
    }
    refreshList(static_cast<int>(configs_.size()) - 1);
    QMessageBox::information(this, tr("Import"), tr("Imported %n configuration(s) from PyCharm.", nullptr, added));
}

QString RunConfigDialog::selectedName() const {
    return current_ >= 0 && current_ < configs_.size() ? configs_[current_].name : QString();
}

}  // namespace je
