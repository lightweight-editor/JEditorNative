#include "core/BackgroundTasks.h"
#include "core/RemoteHost.h"
#include "RemoteCliFixture.h"
#include "ui/MainWindow.h"
#include "ui/RunPanel.h"
#include "ui/ConsoleOutput.h"
#include "ui/SettingsDialog.h"
#include "ui/RemoteInterpretersPage.h"

#include <QAction>
#include <QApplication>
#include <QFutureWatcher>
#include <QLabel>
#include <QScopeGuard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QTemporaryDir>
#include <QtTest>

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
    static void confirm(je::MainWindow& window) {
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
