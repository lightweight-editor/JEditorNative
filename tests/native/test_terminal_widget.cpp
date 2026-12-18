#include "core/PtyProcess.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QProcess>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

constexpr int kTimeoutMs = 15000;
constexpr int kInputConfirmed = 73;

QStringList interactive() {
    return {QCoreApplication::applicationFilePath(), "--read"};
}

int readInput() {
    wchar_t input[128]{};
    DWORD read = 0;
    if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), input, static_cast<DWORD>(std::size(input)), &read, nullptr)) {
        return 1;
    }
    const QString line = QString::fromWCharArray(input, static_cast<int>(read)).trimmed();
    return line == QStringLiteral("snow-雪") ? kInputConfirmed : 2;
}

}  // namespace

class TestTerminalWidget : public QObject {
    Q_OBJECT

private slots:
    void initialPythonConsoleInputCanPrecedeLayout() {
        QTemporaryDir project;
        je::TerminalWidget terminal;
        QSignalSpy done(&terminal, &je::TerminalWidget::finished);
        terminal.start(interactive(), project.path(), QProcessEnvironment::systemEnvironment());
        terminal.sendText(QStringLiteral("snow-雪\r"));
        QVERIFY(terminal.isRunning());
        terminal.show();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), kInputConfirmed);
        QVERIFY(!terminal.isRunning());
    }

    void terminalFailureLeavesTheCommandTabReadable() {
        QTemporaryDir project;
        je::TerminalPanel panel;
        auto* tab = panel.openCommand({project.filePath("missing.exe")}, project.path(),
                                      QProcessEnvironment::systemEnvironment(), "missing");
        QSignalSpy done(tab, &je::TerminalWidget::finished);
        QSignalSpy reason(tab->findChild<je::PtyProcess*>(), &je::PtyProcess::startFailed);
        panel.show();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), -1);
        QCOMPARE(reason.size(), 1);
        QVERIFY(reason.first().first().toString().contains("missing.exe"));
        QCOMPARE(panel.currentTerminal(), tab);
        QVERIFY(!tab->isRunning());
    }

    void closingOneInteractiveTabKeepsTheOtherAlive() {
        QTemporaryDir project;
        je::TerminalPanel panel;
        const auto env = QProcessEnvironment::systemEnvironment();
        auto* first = panel.openCommand(interactive(), project.path(), env, "first");
        QSignalSpy done(first, &je::TerminalWidget::finished);
        panel.show();
        auto* second = panel.openCommand(interactive(), project.path(), env, "second");
        auto* tabs = panel.findChild<QTabWidget*>();
        QTRY_VERIFY_WITH_TIMEOUT(second->findChild<je::PtyProcess*>()->isRunning(), kTimeoutMs);
        QVERIFY(first->isRunning());
        emit tabs->tabCloseRequested(1);
        QCOMPARE(panel.currentTerminal(), first);
        first->sendText(QStringLiteral("snow-雪\r"));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), kInputConfirmed);
    }

    void oversizePasteIsRejectedWithoutSubmittingAPrefix() {
        QTemporaryDir project;
        je::TerminalWidget terminal;
        QSignalSpy done(&terminal, &je::TerminalWidget::finished);
        terminal.start(interactive(), project.path(), QProcessEnvironment::systemEnvironment());
        terminal.sendText(QString(je::PtyProcess::kInputLimit + 1, 'q'));
        QVERIFY(terminal.findChild<QLabel*>());
        terminal.sendText(QStringLiteral("snow-雪\r"));
        terminal.show();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), kInputConfirmed);
    }

    void shellCommandLinesReadBackIntoTheSameArguments() {
        const QStringList bash{"C:\\Program Files\\Git\\bin\\bash.exe", "--login", "-i"};
        QCOMPARE(je::shellCommandLine(bash), QStringLiteral("\"C:\\Program Files\\Git\\bin\\bash.exe\" --login -i"));
        for (const QStringList& command : {bash, QStringList{"pwsh.exe", "-NoLogo"}, QStringList{"a\"b", "\"x", "y z\""}}) {
            QCOMPARE(QProcess::splitCommand(je::shellCommandLine(command)), command);
        }
    }

    void gitBashIsFoundBesideGitAndInTheStandardFolders() {
        QProcessEnvironment none;
        QCOMPARE(je::gitBashCandidates("C:/Program Files/Git/cmd/git.exe", none),
                 QStringList{"C:/Program Files/Git/bin/bash.exe"});
        QCOMPARE(je::gitBashCandidates("D:\\Tools\\Git\\mingw64\\bin\\git.exe", none), QStringList{"D:/Tools/Git/bin/bash.exe"});
        QProcessEnvironment standard;
        standard.insert("ProgramFiles", "C:\\Program Files");
        standard.insert("LOCALAPPDATA", "C:\\Users\\a\\AppData\\Local");
        standard.insert("ProgramW6432", "relative");
        QCOMPARE(je::gitBashCandidates("C:/Program Files/Git/bin/git.exe", standard),
                 (QStringList{"C:/Program Files/Git/bin/bash.exe", "C:/Users/a/AppData/Local/Programs/Git/bin/bash.exe"}));
    }

    void detectedShellsNeverComeFromTheProject() {
        QTemporaryDir project;
        QDir(project.path()).mkpath("bin");
        QFile fake(project.filePath("bin/cmd.exe"));
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.close();
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PATH", QDir::toNativeSeparators(project.filePath("bin")) + ";" + environment.value("PATH"));
        const QString inside = QDir::toNativeSeparators(project.path()).toLower();
        for (const je::ShellChoice& shell : je::detectShells(environment, project.path())) {
            QVERIFY(!shell.command.isEmpty());
            QVERIFY2(!shell.command.first().toLower().startsWith(inside), qPrintable(shell.command.first()));
        }
    }
};

int main(int argc, char** argv) {
    if (argc > 1 && QByteArray(argv[1]) == "--read") {
        return readInput();
    }
    QApplication app(argc, argv);
    TestTerminalWidget test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_terminal_widget.moc"
