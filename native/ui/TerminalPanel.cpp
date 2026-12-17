#include "ui/TerminalPanel.h"

#include "ui/TerminalWidget.h"

#include <QAction>
#include <QDir>
#include <QPushButton>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kEmptyPage = 0;
constexpr int kTabsPage = 1;
constexpr char kCloseOnExitProperty[] = "jeCloseOnExit";

}  // namespace

TerminalPanel::TerminalPanel(QWidget* parent)
    : QWidget(parent),
      stack_(new QStackedWidget(this)),
      tabs_(new QTabWidget(this)),
      empty_(new QWidget(this)),
      shell_(defaultShellCommand()),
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
    auto* plus = new QToolButton(tabs_);
    plus->setText(QStringLiteral("+"));
    plus->setToolTip(tr("New terminal tab (Ctrl+Shift+T)"));
    plus->setAutoRaise(true);
    tabs_->setCornerWidget(plus, Qt::TopRightCorner);
    connect(plus, &QToolButton::clicked, this, &TerminalPanel::newTerminal);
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

TerminalPanel::~TerminalPanel() = default;

QStringList TerminalPanel::defaultShellCommand() {
#ifdef Q_OS_WIN
    if (!QStandardPaths::findExecutable(QStringLiteral("pwsh")).isEmpty()) {
        return {QStringLiteral("pwsh.exe"), QStringLiteral("-NoLogo")};
    }
    return {QStringLiteral("powershell.exe"), QStringLiteral("-NoLogo")};
#else
    const QString shell = qEnvironmentVariable("SHELL");
    return {shell.isEmpty() ? QStringLiteral("/bin/sh") : shell};
#endif
}

void TerminalPanel::setDefaultShell(const QStringList& command) {
    shell_ = command.isEmpty() ? defaultShellCommand() : command;
}

void TerminalPanel::setContext(const QString& workingDirectory, const QProcessEnvironment& environment) {
    workingDirectory_ = workingDirectory;
    environment_ = environment;
}

void TerminalPanel::openShell(const QString& workingDirectory, const QProcessEnvironment& environment) {
    auto* terminal = new TerminalWidget(tabs_);
    addTerminal(terminal, nextShellTitle(), true);
    terminal->start(shell_, workingDirectory, environment);
}

TerminalWidget* TerminalPanel::openCommand(const QStringList& command, const QString& workingDirectory,
                                           const QProcessEnvironment& environment, const QString& title) {
    auto* terminal = new TerminalWidget(tabs_);
    addTerminal(terminal, title, false);
    terminal->start(command, workingDirectory, environment);
    return terminal;
}

void TerminalPanel::showTerminal(TerminalWidget* terminal) {
    if (tabs_->indexOf(terminal) >= 0) {
        tabs_->setCurrentWidget(terminal);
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
    return qobject_cast<TerminalWidget*>(tabs_->currentWidget());
}

QString TerminalPanel::nextShellTitle() const {
    // 和 PyCharm 一樣叫 Local、Local (2)… / Named Local, Local (2)… as in PyCharm.
    const QString base = tr("Local");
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

void TerminalPanel::addTerminal(TerminalWidget* terminal, const QString& title, bool closeOnExit) {
    terminal->setProperty(kCloseOnExitProperty, closeOnExit);
    const int index = tabs_->addTab(terminal, title);
    tabs_->setCurrentIndex(index);
    updateEmptyState();
    connect(terminal, &TerminalWidget::locationActivated, this, &TerminalPanel::locationActivated);
    connect(terminal, &TerminalWidget::titleChanged, this, [this, terminal](const QString& text) {
        tabs_->setTabToolTip(tabs_->indexOf(terminal), text);
    });
    connect(terminal, &TerminalWidget::finished, this, [this, terminal](int exitCode) {
        // 殼層結束（例如打了 exit）就關掉分頁；指令分頁留著讓人看結果或錯誤
        // A shell that exits (say, after `exit`) closes its tab; a command tab stays so its result
        // or error can be read.
        const int at = tabs_->indexOf(terminal);
        if (at >= 0 && terminal->property(kCloseOnExitProperty).toBool() && exitCode == 0) {
            closeTerminal(at);
        }
    });
    terminal->setFocus();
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
