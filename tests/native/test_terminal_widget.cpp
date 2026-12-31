#include "core/PtyProcess.h"
#include "core/TerminalKeys.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QDropEvent>
#include <QLabel>
#include <QMimeData>
#include <QProcess>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdio>
#endif

namespace {

constexpr int kTimeoutMs = 15000;
constexpr int kInputConfirmed = 73;

QStringList interactive() {
    return {QCoreApplication::applicationFilePath(), "--read"};
}

#ifdef Q_OS_WIN
int readInput(const QString& expected) {
    wchar_t input[512]{};
    DWORD read = 0;
    if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), input, static_cast<DWORD>(std::size(input)), &read, nullptr)) {
        return 1;
    }
    const QString line = QString::fromWCharArray(input, static_cast<int>(read)).trimmed();
    return line == expected ? kInputConfirmed : 2;
}
#else
int readInput(const QString& expected) {
    char input[512]{};
    if (std::fgets(input, sizeof(input), stdin) == nullptr) {
        return 1;
    }
    const QString line = QString::fromUtf8(input).trimmed();
    return line == expected ? kInputConfirmed : 2;
}
#endif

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

#ifdef Q_OS_WIN
    /// 從終端機進入 WSL 時，名稱要一起帶進去，原本要帶的也要留著 / Entering WSL from a terminal takes its name along and keeps what was to be taken before.
    void theNameOfATerminalGoesAlongIntoWsl() {
        QTemporaryDir project;
        je::TerminalWidget terminal;
        QSignalSpy done(&terminal, &je::TerminalWidget::finished);
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("WSLENV", "OTHER/p");
        terminal.start(QStringList{"cmd.exe", "/c", "echo %WSLENV%>shared.txt"}, project.path(), environment);
        terminal.show();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QFile shared(project.filePath("shared.txt"));
        QVERIFY(shared.open(QIODevice::ReadOnly));
        QCOMPARE(shared.readAll().trimmed(), QByteArray("OTHER/p:JEDITOR_TERMINAL/u"));
    }
#endif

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

    /// 接續多個代理時一次開好幾個分頁，被蓋住的也要馬上執行 / Continuing several agents opens several tabs at once, and the covered ones have to run at once too.
    void terminalsOpenedTogetherAllStart() {
        QTemporaryDir project;
        je::TerminalPanel panel;
        panel.resize(900, 300);
        panel.show();
        const auto env = QProcessEnvironment::systemEnvironment();
        QList<je::TerminalWidget*> terminals;
        for (const char* name : {"first", "second", "third"}) {
            terminals.append(panel.openCommand(interactive(), project.path(), env, name));
        }
        QCOMPARE(panel.currentTerminal(), terminals.last());
        for (je::TerminalWidget* terminal : std::as_const(terminals)) {
            QTRY_VERIFY_WITH_TIMEOUT(terminal->processId() > 0, kTimeoutMs);
        }
        for (je::TerminalWidget* terminal : std::as_const(terminals)) {
            QSignalSpy done(terminal, &je::TerminalWidget::finished);
            terminal->sendText(QStringLiteral("snow-雪\r"));
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
            QCOMPARE(done.first().first().toInt(), kInputConfirmed);
        }
    }

    /// 拖進來的檔案變成路徑，檔案留在原處；網址不收 / Dropped files turn into their path and stay where they are; web addresses are not taken.
    void droppedFilesArriveAsPaths() {
        QTemporaryDir project;
        const QString path = project.filePath(QString::fromUtf8("畫面 1.png"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        je::TerminalWidget terminal;
        terminal.resize(900, 300);
        QSignalSpy done(&terminal, &je::TerminalWidget::finished);
        terminal.start(interactive() + QStringList{je::droppedPathText(path, QCoreApplication::applicationFilePath())}, project.path(), QProcessEnvironment::systemEnvironment());
        terminal.show();
        auto* pty = terminal.findChild<je::PtyProcess*>();
        QTRY_VERIFY_WITH_TIMEOUT(pty->isRunning(), kTimeoutMs);

        const auto drop = [&terminal](const QUrl& url) {
            QMimeData data;
            data.setUrls({url});
            QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(terminal.viewport(), &enter);
            QDropEvent event(QPointF(5, 5), Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
            event.setDropAction(Qt::MoveAction);
            event.ignore();
            QCoreApplication::sendEvent(terminal.viewport(), &event);
            return enter.isAccepted() && event.isAccepted() && event.dropAction() == Qt::CopyAction;
        };
        QVERIFY(!drop(QUrl("https://example.invalid/a.png")));
        QVERIFY(drop(QUrl::fromLocalFile(path)));
        terminal.sendText(QStringLiteral("\r"));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QCOMPARE(done.first().first().toInt(), kInputConfirmed);
        QVERIFY(QFile::exists(path));
        // 程式結束後不收 / Not taken once the program has ended.
        QVERIFY(!drop(QUrl::fromLocalFile(path)));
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
#ifndef Q_OS_WIN
        QSKIP("Git for Windows only");
#endif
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
#ifdef Q_OS_WIN
        QFile fake(project.filePath("bin/cmd.exe"));
#else
        QFile fake(project.filePath("bin/bash"));
#endif
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.close();
#ifndef Q_OS_WIN
        QVERIFY(fake.setPermissions(fake.permissions() | QFileDevice::ExeOwner));
#endif
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PATH", QDir::toNativeSeparators(project.filePath("bin")) + QDir::listSeparator()
                                       + environment.value("PATH"));
        const QString inside = QDir::toNativeSeparators(project.path()).toLower();
        for (const je::ShellChoice& shell : je::detectShells(environment, project.path())) {
            QVERIFY(!shell.command.isEmpty());
            QVERIFY2(!shell.command.first().toLower().startsWith(inside), qPrintable(shell.command.first()));
        }
    }
};

int main(int argc, char** argv) {
    if (argc > 1 && QByteArray(argv[1]) == "--read") {
        // 經由 Qt 讀參數，Windows 上才不會丟失中文 / Read the argument through Qt, which keeps Chinese text on Windows.
        const QCoreApplication app(argc, argv);
        return readInput(app.arguments().value(2, QStringLiteral("snow-雪")));
    }
    QApplication app(argc, argv);
    TestTerminalWidget test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_terminal_widget.moc"
