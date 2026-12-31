#include "ui/TerminalPanel.h"

#include "core/LspTypes.h"
#include "core/RemoteJobs.h"
#include "ui/AgentMonitor.h"
#include "ui/IconButton.h"
#include "ui/TerminalWidget.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kEmptyPage = 0;
constexpr int kTabsPage = 1;
constexpr char kCloseOnExitProperty[] = "jeCloseOnExit";

#ifdef Q_OS_WIN
bool insideProject(const QString& path, const QString& project) {
    return !project.isEmpty() && pathKey(path).startsWith(pathKey(project) + u'/');
}

QString findGitBash(const QProcessEnvironment& environment, const QString& project) {
    const QString git = trustedClient(QStringLiteral("git"), environment, project);
    for (const QString& candidate : gitBashCandidates(git, environment)) {
        const QFileInfo info(candidate);
        const QString absolute = info.isFile() && info.isExecutable() ? info.canonicalFilePath() : QString();
        if (!absolute.isEmpty() && !insideProject(absolute, project) && !insideProject(candidate, project)) {
            return absolute;
        }
    }
    return {};
}
#endif

}  // namespace

QList<ShellChoice> detectShells(const QProcessEnvironment& environment, const QString& project) {
    QList<ShellChoice> shells;
    const auto add = [&shells](const QString& name, const QString& program, const QStringList& arguments) {
        if (!program.isEmpty()) {
            shells.append({name, QStringList{QDir::toNativeSeparators(program)} + arguments});
        }
    };
    const auto find = [&environment, &project](const QString& name) { return trustedClient(name, environment, project); };
#ifdef Q_OS_WIN
    const QStringList noLogo{QStringLiteral("-NoLogo")};
    add(QStringLiteral("PowerShell 7"), find(QStringLiteral("pwsh")), noLogo);
    add(QStringLiteral("Windows PowerShell"), find(QStringLiteral("powershell")), noLogo);
    add(QStringLiteral("Command Prompt"), find(QStringLiteral("cmd")), {});
    add(QStringLiteral("Git Bash"), findGitBash(environment, project), {QStringLiteral("--login"), QStringLiteral("-i")});
    add(QStringLiteral("WSL"), find(QStringLiteral("wsl")), {});
#else
    for (const QString& name : {QStringLiteral("bash"), QStringLiteral("zsh"), QStringLiteral("fish"), QStringLiteral("sh")}) {
        add(name, find(name), {});
    }
#endif
    return shells;
}

QStringList gitBashCandidates(const QString& gitProgram, const QProcessEnvironment& environment) {
    QStringList candidates;
    const auto parent = [](const QString& path) { return QFileInfo(path).absolutePath(); };
    const auto named = [](const QString& path, QLatin1StringView name) {
        return QFileInfo(path).fileName().compare(name, Qt::CaseInsensitive) == 0;
    };
    const QString bash = QStringLiteral("/bin/bash.exe");
    if (!gitProgram.isEmpty()) {
        // git.exe 在 <Git>\cmd、<Git>\bin 或 <Git>\mingw64\bin；bash.exe 在 <Git>\bin
        // git.exe lives in <Git>\cmd, <Git>\bin or <Git>\mingw64\bin; bash.exe lives in <Git>\bin.
        const QString folder = parent(QDir::fromNativeSeparators(gitProgram));
        const bool mingw = named(folder, QLatin1StringView("bin")) && named(parent(folder), QLatin1StringView("mingw64"));
        candidates.append(parent(mingw ? parent(folder) : folder) + bash);
    }
    for (const char* variable : {"ProgramW6432", "ProgramFiles"}) {
        const QString root = QDir::fromNativeSeparators(environment.value(QLatin1StringView(variable)));
        if (QDir::isAbsolutePath(root)) {
            candidates.append(QDir::cleanPath(root + QStringLiteral("/Git")) + bash);
        }
    }
    const QString local = QDir::fromNativeSeparators(environment.value(QStringLiteral("LOCALAPPDATA")));
    if (QDir::isAbsolutePath(local)) {
        candidates.append(QDir::cleanPath(local + QStringLiteral("/Programs/Git")) + bash);
    }
    candidates.removeDuplicates();
    return candidates;
}

QString shellCommandLine(const QStringList& command) {
    QStringList parts;
    for (QString argument : command) {
        const bool plain = !argument.isEmpty()
                           && std::none_of(argument.cbegin(), argument.cend(), [](QChar c) { return c.isSpace() || c == u'"'; });
        if (!plain) {
            // splitCommand 把三個連續引號讀成一個字面引號 / splitCommand reads three quotes as one literal quote.
            argument.replace(QStringLiteral("\""), QStringLiteral("\"\"\""));
            argument = u'"' + argument + u'"';
        }
        parts.append(argument);
    }
    return parts.join(u' ');
}

TerminalPanel::TerminalPanel(QWidget* parent)
    : QWidget(parent),
      stack_(new QStackedWidget(this)),
      tabs_(new QTabWidget(this)),
      empty_(new QWidget(this)),
      shellMenu_(new QMenu(this)),
      workingDirectory_(QDir::currentPath()),
      environment_(QProcessEnvironment::systemEnvironment()) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(stack_);

    auto* emptyLayout = new QVBoxLayout(empty_);
    auto* newButton = new QPushButton(tr("New Terminal (Ctrl+Shift+T)"), empty_);
    emptyLayout->addStretch();
    emptyLayout->addWidget(newButton, 0, Qt::AlignCenter);
    emptyLayout->addStretch();
    connect(newButton, &QPushButton::clicked, this, &TerminalPanel::newTerminal);

    tabs_->setDocumentMode(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    auto* corner = new QWidget(tabs_);
    auto* cornerLayout = new QHBoxLayout(corner);
    cornerLayout->setContentsMargins(0, 0, 0, 0);
    cornerLayout->setSpacing(0);
    auto* plus = new QToolButton(corner);
    plus->setText(QStringLiteral("+"));
    plus->setToolTip(tr("New terminal tab (Ctrl+Shift+T)"));
    showIconOnly(plus, IconId::Plus);
    // 和 PyCharm 一樣，+ 旁邊的箭頭選這一個分頁要用的殼層，預設不變
    // As in PyCharm, the arrow next to + picks the shell for one tab; the default stays.
    auto* shells = new QToolButton(corner);
    shells->setToolTip(tr("New terminal tab with another shell"));
    showIconOnly(shells, IconId::ChevronDown);
    cornerLayout->addWidget(plus);
    cornerLayout->addWidget(shells);
    tabs_->setCornerWidget(corner, Qt::TopRightCorner);
    connect(plus, &QToolButton::clicked, this, &TerminalPanel::newTerminal);
    // 不用 setMenu：那會在箭頭旁再畫一個選單記號 / Not setMenu, which would draw a second menu marker by the arrow.
    connect(shells, &QToolButton::clicked, this, [this, shells] { shellMenu_->popup(shells->mapToGlobal(QPoint(0, shells->height()))); });
    connect(shellMenu_, &QMenu::aboutToShow, this, &TerminalPanel::populateShellMenu);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &TerminalPanel::closeTerminal);

    stack_->insertWidget(kEmptyPage, empty_);
    stack_->insertWidget(kTabsPage, tabs_);
    auto* newTab = new QAction(tr("New Terminal Tab"), this);
    newTab->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    newTab->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(newTab, &QAction::triggered, this, &TerminalPanel::newTerminal);
    addAction(newTab);
    updateEmptyState();
}

TerminalPanel::~TerminalPanel() {
    // 終端機在這個物件的成員之後才刪除，不能再通知它；程式已經結束的不在 agents_ 裡，但分頁還在
    // The terminals are deleted after this object's members, so they must not report any more. One whose program has ended is no longer
    // in agents_, yet its tab is still there.
    for (TerminalWidget* terminal : findChildren<TerminalWidget*>()) {
        terminal->disconnect(this);
    }
}

QStringList TerminalPanel::openTerminals() const {
    QStringList names;
    for (auto it = agents_.cbegin(); it != agents_.cend(); ++it) {
        names.append(it.key()->name());
    }
    return names;
}

QHash<qint64, QString> TerminalPanel::processes() const {
    QHash<qint64, QString> processes;
    for (auto it = agents_.cbegin(); it != agents_.cend(); ++it) {
        if (const qint64 process = it.key()->processId(); process > 0) {
            processes.insert(process, it.key()->name());
        }
    }
    return processes;
}

void TerminalPanel::setDefaultShell(const QStringList& command) {
    shell_ = command.isEmpty() ? std::nullopt : std::make_optional(command);
}

void TerminalPanel::setContext(const QString& workingDirectory, const QProcessEnvironment& environment) {
    if (workingDirectory != workingDirectory_) {
        shells_.reset();
    }
    workingDirectory_ = workingDirectory;
    environment_ = environment;
}

void TerminalPanel::openShell(const QString& workingDirectory, const QProcessEnvironment& environment) {
    auto* terminal = new TerminalWidget(tabs_);
    addTerminal(terminal, terminal, nextShellTitle(tr("Local")), true);
    terminal->start(shell_, workingDirectory, environment);
}

void TerminalPanel::newTerminalWith(const ShellChoice& shell) {
    if (shell.command.isEmpty()) {
        newTerminal();
        return;
    }
    auto* terminal = new TerminalWidget(tabs_);
    addTerminal(terminal, terminal, nextShellTitle(shell.name), true);
    terminal->start(shell.command, workingDirectory_, environment_);
}

void TerminalPanel::populateShellMenu() {
    shellMenu_->clear();
    connect(shellMenu_->addAction(tr("Default Shell")), &QAction::triggered, this, &TerminalPanel::newTerminal);
    shellMenu_->addSeparator();
    if (!shells_) {
        shellMenu_->addAction(tr("Detecting shells…"))->setEnabled(false);
        detectShellsLater();
        return;
    }
    if (shells_->isEmpty()) {
        shellMenu_->addAction(tr("No other shells found"))->setEnabled(false);
    }
    for (const ShellChoice& shell : std::as_const(*shells_)) {
        QAction* action = shellMenu_->addAction(shell.name);
        action->setToolTip(shellCommandLine(shell.command));
        connect(action, &QAction::triggered, this, [this, shell] { newTerminalWith(shell); });
    }
}

void TerminalPanel::detectShellsLater() {
    if (detecting_) {
        return;
    }
    detecting_ = true;
    auto* watcher = new QFutureWatcher<QList<ShellChoice>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, project = workingDirectory_] {
        watcher->deleteLater();
        detecting_ = false;
        // 偵測期間換了專案就丟掉結果，下次打開選單再找 / A project switch during detection drops the result;
        // the next menu opening looks again.
        if (project == workingDirectory_) {
            shells_ = watcher->result();
        }
        if (shellMenu_->isVisible()) {
            populateShellMenu();
        }
    });
    watcher->setFuture(QtConcurrent::run(&detectShells, environment_, workingDirectory_));
}

TerminalWidget* TerminalPanel::openCommand(const QStringList& command, const QString& workingDirectory,
                                           const QProcessEnvironment& environment, const QString& title) {
    auto* terminal = new TerminalWidget(tabs_);
    addTerminal(terminal, terminal, title, false);
    terminal->start(command, workingDirectory, environment);
    return terminal;
}

void TerminalPanel::addCommandPage(QWidget* page, TerminalWidget* terminal, const QString& title) {
    addTerminal(page, terminal, title, false);
}

void TerminalPanel::showTerminal(TerminalWidget* terminal) {
    if (const int index = pageIndex(terminal); index >= 0) {
        tabs_->setCurrentIndex(index);
    }
}

void TerminalPanel::newTerminal() {
    openShell(workingDirectory_, environment_);
}

void TerminalPanel::focusTerminal() {
    if (tabs_->count() == 0) {
        shownOnce_ = true;
        newTerminal();
    }
    if (TerminalWidget* terminal = currentTerminal()) {
        terminal->setFocus();
    }
}

TerminalWidget* TerminalPanel::currentTerminal() const {
    return terminalIn(tabs_->currentWidget());
}

TerminalWidget* TerminalPanel::terminalIn(QWidget* page) {
    if (auto* terminal = qobject_cast<TerminalWidget*>(page)) {
        return terminal;
    }
    return page != nullptr ? page->findChild<TerminalWidget*>() : nullptr;
}

int TerminalPanel::pageIndex(const TerminalWidget* terminal) const {
    for (int index = 0; terminal != nullptr && index < tabs_->count(); ++index) {
        if (terminalIn(tabs_->widget(index)) == terminal) {
            return index;
        }
    }
    return -1;
}

QString TerminalPanel::nextShellTitle(const QString& base) const {
    // 和 PyCharm 一樣叫 Local、Local (2)… / Named Local, Local (2)… as in PyCharm.
    QStringList used;
    for (int index = 0; index < tabs_->count(); ++index) {
        used.append(tabs_->tabText(index));
    }
    if (!used.contains(base)) {
        return base;
    }
    for (int number = 2;; ++number) {
        const QString candidate = QStringLiteral("%1 (%2)").arg(base).arg(number);
        if (!used.contains(candidate)) {
            return candidate;
        }
    }
}

void TerminalPanel::addTerminal(QWidget* page, TerminalWidget* terminal, const QString& title, bool closeOnExit) {
    terminal->setProperty(kCloseOnExitProperty, closeOnExit);
    // 一次開好幾個時，前一個還沒啟動就會被蓋住，要點開分頁才會動，所以先讓它啟動
    // When several are opened at once, the one before would be covered before it started and would wait until its tab is selected.
    if (TerminalWidget* covered = currentTerminal()) {
        covered->startPending();
    }
    const int index = tabs_->addTab(page, title);
    tabs_->setCurrentIndex(index);
    updateEmptyState();
    connect(terminal, &TerminalWidget::locationActivated, this, &TerminalPanel::locationActivated);
    connect(terminal, &TerminalWidget::titleChanged, this, [this, terminal](const QString& text) {
        tabs_->setTabToolTip(pageIndex(terminal), text);
    });
    followAgent(terminal);
    connect(terminal, &TerminalWidget::finished, this, [this, terminal](int exitCode) {
        // 殼層結束（例如打了 exit）就關掉分頁；指令分頁留著讓人看結果或錯誤
        // A shell that exits (say, after `exit`) closes its tab; a command tab stays so its result
        // or error can be read.
        const int at = pageIndex(terminal);
        if (at >= 0 && terminal->property(kCloseOnExitProperty).toBool() && exitCode == 0) {
            closeTerminal(at);
        }
    });
    terminal->setFocus();
}

void TerminalPanel::followAgent(TerminalWidget* terminal) {
    connect(terminal, &TerminalWidget::titleChanged, this, [this, terminal](const QString& title) {
        if (agents_[terminal].titleChanged(title)) {
            reportAgent(terminal);
        }
    });
    connect(terminal, &TerminalWidget::attentionWanted, this, [this, terminal](const QString& text) {
        if (agents_[terminal].attention(text)) {
            reportAgent(terminal);
        }
    });
    connect(terminal, &TerminalWidget::submitted, this, [this, terminal] {
        if (agents_[terminal].submitted()) {
            reportAgent(terminal);
        }
    });
    const auto gone = [this, terminal, name = terminal->name()] {
        if (agents_.remove(terminal)) {
            emit agentGone(name);
        }
    };
    agents_.insert(terminal, {});
    connect(terminal, &TerminalWidget::finished, this, gone);
    connect(terminal, &QObject::destroyed, this, gone);
}

void TerminalPanel::reportAgent(TerminalWidget* terminal) {
    const TerminalAgent& agent = agents_[terminal];
    if (!agent.phase()) {
        emit agentGone(terminal->name());
        return;
    }
    const QString title = titleWithoutStatus(terminal->title());
    emit agentChanged({{}, title.isEmpty() ? tabs_->tabText(pageIndex(terminal)) : title, terminal->workingDirectory(), terminal->name(), *agent.phase(), agent.message(),
                       QDateTime::currentDateTimeUtc()});
}

TerminalWidget* TerminalPanel::terminalNamed(const QString& name) const {
    for (int index = 0; index < tabs_->count(); ++index) {
        if (TerminalWidget* terminal = terminalIn(tabs_->widget(index)); terminal != nullptr && terminal->name() == name) {
            return terminal;
        }
    }
    return nullptr;
}

void TerminalPanel::closeTerminalNamed(const QString& name) {
    if (const TerminalWidget* terminal = terminalNamed(name)) {
        closeTerminal(pageIndex(terminal));
    }
}

void TerminalPanel::showAgents(const QList<AgentSession>& agents) {
    for (int index = 0; index < tabs_->count(); ++index) {
        const TerminalWidget* terminal = terminalIn(tabs_->widget(index));
        const auto agent = std::find_if(agents.cbegin(), agents.cend(), [terminal](const AgentSession& each) { return terminal != nullptr && each.terminal == terminal->name(); });
        tabs_->setTabIcon(index, agent == agents.cend() ? QIcon() : agentIcon(agent->phase));
    }
}

void TerminalPanel::closeTerminal(int index) {
    QWidget* page = tabs_->widget(index);
    if (page == nullptr) {
        return;
    }
    tabs_->removeTab(index);
    page->deleteLater();
    updateEmptyState();
    if (TerminalWidget* terminal = currentTerminal()) {
        terminal->setFocus();
    }
}

void TerminalPanel::updateEmptyState() {
    stack_->setCurrentIndex(tabs_->count() == 0 ? kEmptyPage : kTabsPage);
}

void TerminalPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!shownOnce_) {
        shownOnce_ = true;
        if (tabs_->count() == 0) {
            newTerminal();
        }
    }
}

}  // namespace je
