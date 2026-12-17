#include "ui/RunConfigDialog.h"
#include "ui/RunJobs.h"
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
#include <QSet>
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
    targetBrowse_->setVisible(kind != Kind::Tox && kind != Kind::Module);
    static_cast<QFormLayout*>(form_->layout())->setRowVisible(outputDirectory_, kind == Kind::Sphinx);
    QString target;
    QString options;
    interpreter_->setPlaceholderText(kind == Kind::Shell ? tr("Required: bash, pwsh or another shell executable")
                                                         : tr("Project interpreter"));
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
}

void RunConfigDialog::storeCurrent() {
    if (current_ < 0 || current_ >= configs_.size()) {
        return;
    }
    RunConfig& config = configs_[current_];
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

QString RunConfigDialog::selectedName() const {
    return current_ >= 0 && current_ < configs_.size() ? configs_[current_].name : QString();
}

}  // namespace je
