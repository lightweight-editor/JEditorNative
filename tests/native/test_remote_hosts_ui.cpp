#include "core/RemoteHost.h"
#include "RemoteCliFixture.h"
#include "ui/MainWindow.h"
#include "ui/SettingsDialog.h"
#include "ui/RemoteInterpretersPage.h"

#include <QAction>
#include <QApplication>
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

private:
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
