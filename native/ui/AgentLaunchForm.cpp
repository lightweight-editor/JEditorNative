#include "ui/AgentLaunchForm.h"

#include "core/Settings.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFontMetrics>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 520;
constexpr int kPromptLines = 5;
constexpr int kSetupLines = 2;
constexpr int kTextMargin = 12;
constexpr char kSetupKey[] = "worktreeSetup";
constexpr char kLastAgentKey[] = "agents/last";
constexpr char kNoAgent[] = "none";
constexpr char kOtherAgent[] = "other";

QString commandKey(const QString& agent) {
    return QStringLiteral("agents/%1/command").arg(agent);
}

QPlainTextEdit* textField(const QString& name, int lines, QWidget* parent) {
    auto* field = new QPlainTextEdit(parent);
    field->setObjectName(name);
    field->setTabChangesFocus(true);
    field->setFixedHeight(QFontMetrics(field->font()).lineSpacing() * lines + scaled(kTextMargin));
    return field;
}

}  // namespace

AgentLaunchForm::AgentLaunchForm(Purpose purpose, QString mainPath, QWidget* parent)
    : QWidget(parent), purpose_(purpose), mainPath_(std::move(mainPath)), agent_(new QComboBox(this)), command_(new QLineEdit(this)),
      prompt_(textField(QStringLiteral("agentPrompt"), kPromptLines, this)), setup_(textField(QStringLiteral("worktreeSetup"), kSetupLines, this)) {
    agent_->setObjectName(QStringLiteral("agentChoice"));
    command_->setObjectName(QStringLiteral("agentCommand"));
    if (purpose == Purpose::NewWorktree) {
        agent_->addItem(tr("None"), QLatin1StringView(kNoAgent));
    }
    for (const AgentProgram& agent : knownAgents()) {
        agent_->addItem(agent.name, agent.command);
    }
    agent_->addItem(tr("Other"), QLatin1StringView(kOtherAgent));
    prompt_->setPlaceholderText(tr("What should it do? You can also type this in its terminal later."));
    setup_->setPlaceholderText(tr("One command per line, for example: uv sync"));
    auto* form = new QFormLayout(this);
    form->setContentsMargins({});
    if (purpose == Purpose::NewWorktree) {
        form->addRow(tr("Run first:"), setup_);
        setup_->setPlainText(openSettings()->value(projectKey(mainPath_, kSetupKey)).toString());
    } else {
        setup_->hide();
    }
    form->addRow(tr("Agent:"), agent_);
    form->addRow(tr("Command:"), command_);
    form->addRow(tr("Task:"), prompt_);
    connect(agent_, &QComboBox::currentIndexChanged, this, &AgentLaunchForm::chooseAgent);
    connect(command_, &QLineEdit::textChanged, this, &AgentLaunchForm::changed);
    connect(prompt_, &QPlainTextEdit::textChanged, this, &AgentLaunchForm::changed);
    const int last = agent_->findData(openSettings()->value(QLatin1StringView(kLastAgentKey)));
    agent_->setCurrentIndex(std::max(last, 0));
    chooseAgent();
}

void AgentLaunchForm::chooseAgent() {
    const QString agent = agent_->currentData().toString();
    const bool some = agent != QLatin1StringView(kNoAgent);
    command_->setEnabled(some);
    prompt_->setEnabled(some);
    command_->setText(!some ? QString() : openSettings()->value(commandKey(agent), agent == QLatin1StringView(kOtherAgent) ? QString() : agent).toString());
    emit changed();
}

AgentRequest AgentLaunchForm::value() const {
    AgentRequest request;
    if (command_->isEnabled()) {
        request.command = command_->text().trimmed();
        request.prompt = prompt_->toPlainText().trimmed();
    }
    if (purpose_ == Purpose::NewWorktree) {
        for (const QString& line : setup_->toPlainText().split(u'\n')) {
            if (!line.trimmed().isEmpty()) {
                request.setup.append(line.trimmed());
            }
        }
    }
    return request;
}

void AgentLaunchForm::setPrompt(const QString& prompt) {
    prompt_->setPlainText(prompt);
}

bool AgentLaunchForm::isValid() const {
    return !command_->isEnabled() || (!QProcess::splitCommand(command_->text()).isEmpty() && prompt_->toPlainText().size() <= kMaxAgentPrompt);
}

void AgentLaunchForm::remember() const {
    const auto settings = openSettings();
    const QString agent = agent_->currentData().toString();
    settings->setValue(QLatin1StringView(kLastAgentKey), agent);
    if (command_->isEnabled()) {
        settings->setValue(commandKey(agent), command_->text().trimmed());
    }
    if (purpose_ == Purpose::NewWorktree) {
        settings->setValue(projectKey(mainPath_, kSetupKey), setup_->toPlainText().trimmed());
    }
}

StartAgentDialog::StartAgentDialog(const QString& folder, const QString& mainPath, const QString& prompt, QWidget* parent)
    : QDialog(parent), form_(new AgentLaunchForm(AgentLaunchForm::Purpose::ExistingWorktree, mainPath, this)) {
    setObjectName(QStringLiteral("startAgentDialog"));
    setWindowTitle(tr("Start Agent"));
    setMinimumWidth(scaled(kDialogWidth));
    form_->setPrompt(prompt);
    auto* where = new QLabel(tr("The agent starts in a terminal in %1. It asks for permission as you have set it up.").arg(QDir::toNativeSeparators(folder)), this);
    where->setWordWrap(true);
    where->setTextFormat(Qt::PlainText);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Start"));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(where);
    layout->addWidget(form_);
    layout->addWidget(buttons);
    const auto validate = [this, buttons] { buttons->button(QDialogButtonBox::Ok)->setEnabled(form_->isValid()); };
    connect(form_, &AgentLaunchForm::changed, this, validate);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        form_->remember();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    validate();
}

}  // namespace je
