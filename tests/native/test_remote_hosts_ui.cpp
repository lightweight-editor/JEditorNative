#include "core/BackgroundTasks.h"
#include "core/BreakpointStore.h"
#include "core/RemoteHost.h"
#include "RemoteCliFixture.h"
#include "ui/MainWindow.h"
#include "ui/RunPanel.h"
#include "ui/ConsoleOutput.h"
#include "ui/CodeEditor.h"
#include "ui/RemoteHostsPanel.h"
#include "ui/SettingsDialog.h"
#include "ui/RemoteInterpretersPage.h"
#include "ui/DebugSession.h"
#include "ui/DeploymentQueue.h"

#include <QAction>
#include <QApplication>
#include <QFutureWatcher>
#include <QLabel>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QSpinBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

namespace {

QAction* actionNamed(je::MainWindow& window, const QString& title) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text().remove(u'&') == title) {
            return action;
        }
    }
    return nullptr;
}

}  // namespace

class TestRemoteHostsUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
    }

    void settingsPageRequiresAnOpenProject() {
        je::MainWindow window;
        auto* action = actionNamed(window, "Settings…");
        QVERIFY(action);
        bool disabled = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto* dialog = window.findChild<je::SettingsDialog*>()) {
                auto* add = dialog->findChild<QPushButton*>("remoteAdd");
                disabled = add && !add->isEnabled();
                dialog->reject();
            }
        });
        action->trigger();
        QVERIFY2(disabled, "Missing project-specific Remote Interpreters settings");
    }

    void addEditAndRemoveProfilesOnlyPersistWhenApplied() {
        QTemporaryDir project;
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        je::RemoteInterpretersPage page(project.path());
        auto* add = page.findChild<QPushButton*>("remoteAdd");
        QVERIFY(add && add->isEnabled());
        add->click();
        auto* editor = page.findChild<QDialog*>("remoteHostEditor");
        QVERIFY(editor);
        auto* accept = editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(!accept->isEnabled());
        editor->findChild<QLineEdit*>("remoteName")->setText("Development");
        editor->findChild<QLineEdit*>("remoteAddress")->setText("user:secret@host");
        editor->findChild<QLineEdit*>("remoteRoot")->setText("/srv/project");
        QVERIFY(!accept->isEnabled());
        editor->findChild<QLineEdit*>("remoteAddress")->setText("user@host");
        QVERIFY(accept->isEnabled());
        accept->click();
        QVERIFY(je::remoteHosts(project.path()).isEmpty());
        page.apply();
        QCOMPARE(je::remoteHosts(project.path()).size(), 1);
        QTRY_VERIFY(!page.findChild<QDialog*>("remoteHostEditor"));
        auto* tree = page.findChild<QTreeWidget*>();
        QVERIFY(tree);
        emit tree->itemActivated(tree->currentItem(), 0);
        editor = page.findChild<QDialog*>("remoteHostEditor");
        QVERIFY(editor);
        editor->findChild<QComboBox*>("remoteKind")->setCurrentIndex(1);
        editor->findChild<QLineEdit*>("remoteAddress")->setText("dev-container");
        editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        page.apply();
        QCOMPARE(je::remoteHosts(project.path()).first().kind, je::RemoteHost::Kind::Docker);
        for (auto* button : page.findChildren<QPushButton*>()) {
            if (button->text() == "Remove") {
                button->click();
            }
        }
        page.apply();
        QVERIFY(je::remoteHosts(project.path()).isEmpty());
        QVERIFY(clients.actions().isEmpty());
    }

    void uploadOnlyHostsNeedNoPythonAndAskForTheirPassword() {
        QTemporaryDir project;
        je::RemoteInterpretersPage page(project.path());
        page.findChild<QPushButton*>("remoteAdd")->click();
        auto* editor = page.findChild<QDialog*>("remoteHostEditor");
        QVERIFY(editor);
        auto* kind = editor->findChild<QComboBox*>("remoteKind");
        auto* port = editor->findChild<QSpinBox*>("remotePort");
        editor->findChild<QLineEdit*>("remoteName")->setText("Web space");
        editor->findChild<QLineEdit*>("remoteAddress")->setText("me@web.example");
        editor->findChild<QLineEdit*>("remoteRoot")->setText("/htdocs");
        kind->setCurrentIndex(kind->findData(static_cast<int>(je::RemoteHost::Kind::Ftps)));
        QCOMPARE(port->value(), je::RemoteHost::kDefaultFtpPort);
        QVERIFY(editor->findChild<QLineEdit*>("remotePython")->isHidden());
        kind->setCurrentIndex(kind->findData(static_cast<int>(je::RemoteHost::Kind::Sftp)));
        QCOMPARE(port->value(), je::RemoteHost::kDefaultPort);
        port->setValue(2222);
        kind->setCurrentIndex(kind->findData(static_cast<int>(je::RemoteHost::Kind::Ftp)));
        QCOMPARE(port->value(), 2222);
        editor->findChild<QPushButton*>("remoteTest")->click();
        auto* question = editor->findChild<QInputDialog*>("uploadPassword");
        QVERIFY(question);
        QCOMPARE(question->textEchoMode(), QLineEdit::Password);
        QVERIFY(question->labelText().contains("me@web.example") && question->labelText().contains("unencrypted"));
        question->reject();
        QVERIFY(editor->findChild<QLabel*>("remoteTestResult")->text().isEmpty());
        editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        page.apply();
        QVERIFY(je::remoteHosts(project.path()).isEmpty());
        const auto hosts = je::deploymentHosts(project.path());
        QCOMPARE(hosts.size(), 1);
        QCOMPARE(hosts.first().destination(), QString("FTP me@web.example:2222"));
        je::RemoteInterpretersPage again(project.path());
        QCOMPARE(again.findChild<QTreeWidget*>()->topLevelItemCount(), 1);
    }

    void raspberryPiProfileFollowsTheUserAndTestsTheConnection() {
        QTemporaryDir project;
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        je::RemoteInterpretersPage page(project.path());
        auto* addPi = page.findChild<QPushButton*>("remoteAddPi");
        QVERIFY(addPi && addPi->isEnabled());
        addPi->click();
        auto* editor = page.findChild<QDialog*>("remoteHostEditor");
        QVERIFY(editor);
        auto* address = editor->findChild<QLineEdit*>("remoteAddress");
        auto* root = editor->findChild<QLineEdit*>("remoteRoot");
        QCOMPARE(address->text(), QString("pi@raspberrypi.local"));
        QCOMPARE(editor->findChild<QLineEdit*>("remotePython")->text(), QString("python3"));
        const auto name = QFileInfo(project.path()).fileName();
        QCOMPARE(root->text(), "/home/pi/" + name);
        address->setText("maker@pi5.local");
        QCOMPARE(root->text(), "/home/maker/" + name);
        QVERIFY(clients.actions().isEmpty());
        editor->findChild<QPushButton*>("remoteTest")->click();
        auto* result = editor->findChild<QLabel*>("remoteTestResult");
        QTRY_VERIFY(result->text().contains("Raspberry Pi 4 Model B"));
        QVERIFY(result->text().contains("3.11.2"));
        QCOMPARE(clients.actions(), QByteArray("probe\n"));
        editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        page.apply();
        const auto hosts = je::remoteHosts(project.path());
        QCOMPARE(hosts.size(), 1);
        QCOMPARE(hosts.first().name, QString("Raspberry Pi"));
        QCOMPARE(hosts.first().address, QString("maker@pi5.local"));
    }

    void remoteDebuggingReportsAMissingDebugpyFromTheHost() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        QFile file(project.filePath("blink.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("print('blink')\n");
        file.close();
        je::RemoteHost host;
        host.project = project.path();
        host.name = "Raspberry Pi";
        host.address = "pi@raspberrypi.local";
        host.root = "/home/pi/blink";
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        je::DebugLaunch launch;
        launch.remote = host;
        launch.program = file.fileName();
        QVERIFY(session.start(launch));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QVERIFY(finished.first().first().toBool());
        QVERIFY(session.errorOutput().contains("No module named debugpy"));
        QCOMPARE(clients.actions(), QByteArray("debug\n"));
        QVERIFY(!session.isActive());
    }

    void remoteHostsOpensOnDemandWithoutConnecting() {
        je::MainWindow window;
        QVERIFY(!window.findChild<QWidget*>("remoteHosts"));
        auto* action = actionNamed(window, "Remote Hosts");
        QVERIFY2(action, "Missing Remote Hosts action");
        const auto count = je::BackgroundTasks::instance().active().size();
        action->trigger();
        auto* panel = window.findChild<QWidget*>("remoteHosts");
        QVERIFY(panel);
        auto* connectButton = panel->findChild<QPushButton*>("remoteRefresh");
        QVERIFY(connectButton);
        QVERIFY(!connectButton->isEnabled());
        action->trigger();
        QCOMPARE(window.findChildren<QWidget*>("remoteHosts").size(), 1);
        QCOMPARE(je::BackgroundTasks::instance().active().size(), count);
    }

    void browsingRequiresAUserActionAndCancelsOnProjectSwitch() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir first;
        QTemporaryDir second;
        saveHost(first.path());
        const auto original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(first.path());
        auto* action = actionNamed(window, "Remote Hosts");
        QVERIFY(action);
        action->trigger();
        auto* panel = window.findChild<QWidget*>("remoteHosts");
        QVERIFY(panel);
        auto* refresh = panel->findChild<QPushButton*>("remoteRefresh");
        auto* list = panel->findChild<QTreeWidget*>("remoteFiles");
        QVERIFY(refresh && refresh->isEnabled() && list);
        QVERIFY(clients.actions().isEmpty());
        QVERIFY(panel->minimumSizeHint().width() < 800);
        refresh->click();
        QVERIFY(!refresh->isEnabled());
        QTRY_COMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(clients.actions(), QByteArray("list\n"));
        qputenv("JEDITOR_REMOTE_MODE", "slow");
        refresh->click();
        QTRY_COMPARE(clients.actions(), QByteArray("list\nlist\n"));
        window.openProject(second.path());
        QCOMPARE(list->topLevelItemCount(), 0);
        QVERIFY(!refresh->isEnabled());
        QTRY_VERIFY(panel->findChildren<QFutureWatcherBase*>().isEmpty());
    }

    void openRemoteProjectMirrorsItAndUploadsOnSave() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        const auto original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        QTimer::singleShot(0, [] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const auto fields = dialog->findChildren<QLineEdit*>();
            QCOMPARE(fields.size(), 4);  // 目的地、連接埠的輸入框、資料夾、Python / destination, the port's editor, folder, Python
            fields.at(0)->setText("dev@host.example");
            fields.at(2)->setText("/srv/remote project");
            fields.at(3)->setText("python3");
            dialog->accept();
        });
        auto* open = actionNamed(window, "Open Remote Project…");
        QVERIFY(open);
        open->trigger();
        const QString remote = settings_.filePath("remote");
        QTRY_VERIFY_WITH_TIMEOUT(!QDir(remote).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty(), 10000);
        const QString id = QDir(remote).entryList(QDir::Dirs | QDir::NoDotAndDotDot).first();
        const QString mirror = QDir::cleanPath(QFileInfo(remote + "/" + id + "/remote project").canonicalFilePath());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(mirror + "/src/app.py"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(window.windowTitle().contains("remote project"), 10000);
        QVERIFY(QFile::exists(remote + "/" + id + "/manifest.json"));
        const auto hosts = je::remoteHosts(mirror);
        QCOMPARE(hosts.size(), 1);
        QCOMPARE(hosts.first().root, QString("/srv/remote project"));
        QCOMPARE(clients.actions(), QByteArray("tree\nfetch\n"));

        // 儲存就上傳到遠端 / Saving uploads to the remote.
        auto* queue = window.findChild<je::DeploymentQueue*>();
        QVERIFY(queue);
        QSignalSpy uploaded(queue, &je::DeploymentQueue::finished);
        qputenv("JEDITOR_REMOTE_MODE", "store");
        auto* editor = window.openFile(mirror + "/src/app.py");
        QVERIFY(editor);
        const auto changed = QStringLiteral("print('已更新')\n");
        editor->setPlainText(changed);
        QString error;
        QVERIFY2(editor->save(&error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(uploaded.size(), 1, 10000);
        QCOMPARE(uploaded.first().at(2).toString(), QString());
        QCOMPARE(uploaded.first().at(1).toInt(), 0);
        QCOMPARE(uploaded.first().at(0).toInt(), 1);
        QCOMPARE(clients.uploaded("src/app.py"), changed.toUtf8());
    }

    void folderNavigationAndTaskCancellationDoNotReconnect() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        saveHost(project.path());
        auto profiles = je::remoteHosts(project.path());
        auto container = profiles.front();
        container.name = "Local";
        container.kind = je::RemoteHost::Kind::Docker;
        container.address = "web-dev";
        profiles.append(container);
        je::saveRemoteHosts(project.path(), profiles);
        je::RemoteHostsPanel panel(testHooks());
        panel.refreshProfiles(project.path());
        auto* refresh = panel.findChild<QPushButton*>("remoteRefresh");
        auto* list = panel.findChild<QTreeWidget*>("remoteFiles");
        auto* location = panel.findChild<QLineEdit*>("remoteDirectory");
        auto* profile = panel.findChild<QComboBox*>("remoteProfile");
        auto* up = panel.findChild<QPushButton*>("remoteUp");
        QVERIFY(refresh && list && location && profile && up);
        refresh->click();
        QTRY_COMPARE(list->topLevelItemCount(), 2);
        emit list->itemActivated(list->topLevelItem(0), 0);
        QTRY_COMPARE(location->text(), QString("/srv/project/src"));
        QVERIFY(up->isEnabled());
        up->click();
        QTRY_COMPARE(location->text(), QString("/srv/project"));
        QVERIFY(!up->isEnabled());
        qputenv("JEDITOR_REMOTE_MODE", "slow");
        refresh->click();
        QTRY_COMPARE(clients.actions().count('\n'), 4);
        const auto active = je::BackgroundTasks::instance().active();
        const auto task = std::find_if(active.cbegin(), active.cend(), [](const auto& t) { return t.title.contains("Example"); });
        QVERIFY(task != active.cend());
        je::BackgroundTasks::instance().cancel(task->id);
        QTRY_VERIFY(refresh->isEnabled());
        profile->setCurrentIndex(1);
        QCOMPARE(list->topLevelItemCount(), 0);
        QTRY_VERIFY(panel.findChildren<QFutureWatcherBase*>().isEmpty());
        QCOMPARE(clients.actions().count('\n'), 4);
        qunsetenv("JEDITOR_REMOTE_MODE");
    }

    void changedBuffersBlockTransfersEvenDuringConfirmation() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        saveHost(project.path());
        const auto path = project.filePath("module.py");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(remote_fixture::content());
        file.close();
        bool modified = false;
        bool open = false;
        je::RemoteHostsPanel panel({[path] { return path; }, [&](const auto&) { return modified; }, [&](const auto&) { return open; }});
        panel.refreshProfiles(project.path());
        auto* upload = panel.findChild<QPushButton*>("remoteUpload");
        auto* download = panel.findChild<QPushButton*>("remoteDownload");
        auto* refresh = panel.findChild<QPushButton*>("remoteRefresh");
        auto* list = panel.findChild<QTreeWidget*>("remoteFiles");
        QVERIFY(upload && download && refresh && list);
        upload->click();
        modified = true;
        confirm(panel);
        QTRY_VERIFY(refresh->isEnabled());
        QVERIFY2(clients.actions().isEmpty(), "An edit made during confirmation was ignored");
        modified = false;
        refresh->click();
        QTRY_COMPARE(list->topLevelItemCount(), 2);
        list->setCurrentItem(list->topLevelItem(1));
        download->click();
        open = true;
        confirm(panel);
        QTRY_VERIFY(refresh->isEnabled());
        QCOMPARE(clients.actions(), QByteArray("list\n"));
    }

    void transferConfirmationsDefaultToCancelAndCheckTheDestination() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        saveHost(project.path());
        QFile local(project.filePath("module.py"));
        QVERIFY(local.open(QIODevice::WriteOnly));
        local.write(remote_fixture::content());
        local.close();
        const auto original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        auto* action = actionNamed(window, "Remote Hosts");
        QVERIFY(action);
        action->trigger();
        auto* list = window.findChild<QTreeWidget*>("remoteFiles");
        auto* upload = window.findChild<QPushButton*>("remoteUpload");
        auto* download = window.findChild<QPushButton*>("remoteDownload");
        auto* refresh = window.findChild<QPushButton*>("remoteRefresh");
        QVERIFY(list && upload && download && refresh);
        refresh->click();
        QTRY_COMPARE(list->topLevelItemCount(), 2);
        list->setCurrentItem(list->topLevelItem(1));
        upload->click();
        auto* dialog = window.findChild<QDialog*>("remoteConfirm");
        QVERIFY(dialog);
        QVERIFY(dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->isDefault());
        dialog->reject();
        QTRY_VERIFY(!window.findChild<QDialog*>("remoteConfirm"));
        QCOMPARE(clients.actions(), QByteArray("list\n"));
        upload->click();
        confirm(window);
        QTRY_VERIFY(refresh->isEnabled());
        QCOMPARE(clients.actions(), QByteArray("list\nupload\n"));
        QVERIFY(local.open(QIODevice::WriteOnly));
        local.write("old");
        local.close();
        download->click();
        confirm(window);
        QTRY_VERIFY(refresh->isEnabled());
        QVERIFY(local.open(QIODevice::ReadOnly));
        QCOMPARE(local.readAll(), remote_fixture::content());
        QCOMPARE(clients.actions(), QByteArray("list\nupload\ndownload\n"));
    }

    void tracebacksOpenOnlyMappedFiles() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        saveHost(project.path());
        QFile file(project.filePath("module.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("def task():\n    pass\n");
        file.close();
        const auto original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        window.show();
        auto* action = actionNamed(window, "Remote Hosts");
        QVERIFY(action);
        action->trigger();
        auto* files = window.findChild<QTreeWidget*>("remoteFiles");
        auto* run = window.findChild<QPushButton*>("remoteRun");
        auto* refresh = window.findChild<QPushButton*>("remoteRefresh");
        QVERIFY(files && run && refresh);
        refresh->click();
        QTRY_COMPARE(files->topLevelItemCount(), 2);
        files->setCurrentItem(files->topLevelItem(1));
        run->click();
        confirm(window);
        auto* panel = window.findChild<je::RunPanel*>();
        QTRY_VERIFY(panel->findChild<je::ConsoleOutput*>());
        auto* output = panel->findChild<je::ConsoleOutput*>();
        QTRY_VERIFY(output->toPlainText().contains("outside.py"));
        QSignalSpy plainPaths(panel, &je::RunPanel::locationActivated);
        followTraceback(output, "outside.py");
        QCOMPARE(plainPaths.size(), 0);
        auto find = [&]() -> je::CodeEditor* {
            for (auto* editor : window.findChildren<je::CodeEditor*>()) {
                if (editor->filePath() == file.fileName()) {
                    return editor;
                }
            }
            return nullptr;
        };
        QVERIFY(!find());
        followTraceback(output, "module.py\", line 2");
        QTRY_VERIFY(find());
        QCOMPARE(find()->textCursor().blockNumber(), 1);
        QCOMPARE(plainPaths.size(), 0);
    }

    void runUsesRemoteCopyAndRerunRequestsFreshConsent() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        saveHost(project.path());
        QFile file(project.filePath("module.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("print('local copy')\n");
        file.close();
        const auto original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        auto* action = actionNamed(window, "Remote Hosts");
        QVERIFY(action);
        action->trigger();
        auto* files = window.findChild<QTreeWidget*>("remoteFiles");
        auto* run = window.findChild<QPushButton*>("remoteRun");
        auto* refresh = window.findChild<QPushButton*>("remoteRefresh");
        QVERIFY(files && run && refresh);
        refresh->click();
        QTRY_COMPARE(files->topLevelItemCount(), 2);
        files->setCurrentItem(files->topLevelItem(1));
        run->click();
        auto* args = window.findChild<QLineEdit*>("remoteArguments");
        QVERIFY(args);
        args->setText("--example \"two words\"");
        QCOMPARE(clients.actions(), QByteArray("list\n"));
        confirm(window);
        auto* panel = window.findChild<je::RunPanel*>();
        QTRY_VERIFY(panel->findChild<je::ConsoleOutput*>());
        auto* output = panel->findChild<je::ConsoleOutput*>();
        QTRY_VERIFY(output->toPlainText().contains("remote script is running"));
        QTRY_VERIFY(!panel->isRunning());
        QVERIFY(output->toPlainText().contains("/srv/project/module.py"));
        QVERIFY(!output->toPlainText().contains("base64"));
        QVERIFY(!output->toPlainText().contains("two words"));
        QVERIFY(panel->rerunCurrent());
        auto* pending = window.findChild<QDialog*>("remoteConfirm");
        QVERIFY(pending);
        pending->reject();
        QCOMPARE(clients.actions(), QByteArray("list\nrun\n"));
    }

private:
    static void followTraceback(je::ConsoleOutput* output, const QString& needle) {
        auto cursor = output->document()->find(needle);
        QVERIFY(!cursor.isNull());
        output->setTextCursor(cursor);
        output->ensureCursorVisible();
        QCoreApplication::processEvents();
        const auto point = output->cursorRect(cursor).center();
        QMouseEvent event(QEvent::MouseButtonDblClick, point, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(output->viewport(), &event);
    }

    static je::RemoteHostsPanel::Hooks testHooks() {
        return {[] { return QString(); }, [](const auto&) { return false; }, [](const auto&) { return false; }};
    }

    static void confirm(QWidget& window) {
        auto* dialog = window.findChild<QDialog*>("remoteConfirm");
        QVERIFY(dialog);
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QTRY_VERIFY(!window.findChild<QDialog*>("remoteConfirm"));
    }

    static void saveHost(const QString& project) {
        je::RemoteHost host;
        host.project = project;
        host.name = "Example";
        host.root = "/srv/project";
        host.address = "dev@example.test";
        je::saveRemoteHosts(project, {host});
    }

    QTemporaryDir settings_;
};

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsSet("JEDITOR_REMOTE_LOG")) {
        QCoreApplication app(argc, argv);
        return remote_fixture::isClient() ? remote_fixture::clientMain() : 4;
    }
    QApplication app(argc, argv);
    TestRemoteHostsUi test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_remote_hosts_ui.moc"
