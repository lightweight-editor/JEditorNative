#include "core/Settings.h"
#include "core/SettingsRepository.h"
#include "core/SettingsTransfer.h"
#include "ui/SettingsTransferDialog.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QTimer>
#include <QWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <functional>

namespace {

using je::SettingsCategory;

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

bool git(const QString& folder, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(folder);
    process.start(je::gitExecutable(), arguments);
    return process.waitForFinished(30000) && process.exitCode() == 0;
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 把合法匯出檔改掉一處，看是否整份被拒 / Alter one field of a valid export and expect the whole file to be refused.
QByteArray tampered(const QByteArray& valid, const QString& section, const QString& key, const QJsonValue& value) {
    auto object = QJsonDocument::fromJson(valid).object();
    if (section.isEmpty()) {
        object.insert(key, value);
    } else {
        auto inner = object.value(section).toObject();
        inner.insert(key, value);
        object.insert(section, inner);
    }
    return QJsonDocument(object).toJson();
}

// 模態對話框出現後交給 answer / Hand the modal dialog to answer once it appears.
void answerDialog(const std::function<void(QDialog*)>& answer) {
    auto* timer = new QTimer;
    timer->setInterval(10);
    QObject::connect(timer, &QTimer::timeout, [timer, answer] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            timer->stop();
            timer->deleteLater();
            answer(dialog);
        }
    });
    timer->start();
}

// 預設按鈕必須是保留目前程式的那一個 / The default button must be the one that keeps the current programs.
bool keepsByDefault(QDialog* dialog) {
    const auto* buttons = dialog->findChild<QDialogButtonBox*>();
    for (QAbstractButton* button : buttons->buttons()) {
        const auto* push = qobject_cast<QPushButton*>(button);
        if (push && push->isDefault()) {
            return buttons->buttonRole(button) == QDialogButtonBox::RejectRole;
        }
    }
    return false;
}

}  // namespace

class TestSettingsTransfer : public QObject {
    Q_OBJECT

private slots:
    void onlyAllowlistedKeysAndFilesHaveACategory() {
        QVERIFY(je::settingsCategoryOf("keymap/GoToFile") == SettingsCategory::Keymap);
        QVERIFY(je::settingsCategoryOf("appearance/theme") == SettingsCategory::Appearance);
        QVERIFY(je::settingsCategoryOf("plugins/disabled") == SettingsCategory::Plugins);
        QVERIFY(je::settingsCategoryOf("vcs/gitExecutable") == SettingsCategory::Tools);
        for (const QString key : {"window/geometry", "project/last", "database/sources", "run/interpreter",
                                  "git/commitMessages", "project-1234/root", "editor/", "plugins/other", "keymap"}) {
            QVERIFY2(!je::settingsCategoryOf(key), qPrintable(key));
        }
        QVERIFY(je::settingsFileCategory("snippets.json") == SettingsCategory::LiveTemplates);
        QVERIFY(je::settingsFileCategory("colors/My Scheme (2).icls") == SettingsCategory::ColorSchemes);
        for (const QString path : {"colors/../snippets.json", "colors/sub/a.json", "colors/.hidden.json", "colors/a.txt",
                                   "other.json", "../snippets.json", "colors/a..json/../../x.json"}) {
            QVERIFY2(!je::settingsFileCategory(path), qPrintable(path));
        }
    }

    void exportRoundTripsSettingsAndUserFilesButNeverMachineState() {
        QTemporaryDir source;
        QSettings settings(source.filePath("source.ini"), QSettings::IniFormat);
        settings.setValue("appearance/theme", "light");
        settings.setValue("keymap/GoToFile", QStringList{"Ctrl+Shift+N", "Ctrl+Alt+N"});
        settings.setValue("editor/rightMargin", "100");
        settings.setValue("window/geometry", QByteArray("\x01\x02", 2));
        settings.setValue("database/sources", "secret");
        settings.setValue("project/last", "C:/work");
        write(source.filePath("snippets.json"), R"j([{"trigger":"mn","body":"main()"}])j");
        write(source.filePath("colors/Night.json"), "{\"name\":\"夜\"}");
        write(source.filePath("colors/readme.txt"), "ignored");
        auto bundle = je::collectSettings(settings, je::allSettingsCategories());
        QVERIFY(je::collectSettingsFiles(bundle, source.path()));
        const QByteArray exported = je::encodeSettings(bundle);
        QVERIFY(!exported.contains("secret") && !exported.contains("C:/work"));
        const auto decoded = je::decodeSettings(exported);
        QVERIFY(decoded);
        QCOMPARE(decoded->categories, je::allSettingsCategories());
        QCOMPARE(decoded->values.keys(), QStringList({"appearance/theme", "editor/rightMargin", "keymap/GoToFile"}));
        QCOMPARE(decoded->values.value("keymap/GoToFile").toStringList(), QStringList({"Ctrl+Shift+N", "Ctrl+Alt+N"}));
        QCOMPARE(decoded->files.keys(), QStringList({"colors/Night.json", "snippets.json"}));
        QCOMPARE(decoded->files.value("colors/Night.json"), QByteArray("{\"name\":\"夜\"}"));
    }

    void importReplacesOnlyTheChosenCategories() {
        QTemporaryDir dir;
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("keymap/GoToFile", "Ctrl+Shift+N");
        source.setValue("editor/rightMargin", "80");
        write(dir.filePath("source/snippets.json"), "[]");
        write(dir.filePath("source/colors/Day.icls"), "<scheme/>");
        auto bundle = je::collectSettings(source, je::allSettingsCategories());
        QVERIFY(je::collectSettingsFiles(bundle, dir.filePath("source")));
        const auto decoded = je::decodeSettings(je::encodeSettings(bundle));
        QVERIFY(decoded);
        QSettings target(dir.filePath("target.ini"), QSettings::IniFormat);
        target.setValue("keymap/Obsolete", "F9");
        target.setValue("editor/rightMargin", "120");
        target.setValue("window/state", "kept");
        const QList<SettingsCategory> chosen{SettingsCategory::Keymap, SettingsCategory::ColorSchemes};
        QVERIFY(je::writeSettingsFiles(*decoded, chosen, dir.filePath("target")));
        je::applySettingsValues(*decoded, chosen, target);
        QCOMPARE(target.value("keymap/GoToFile").toString(), QString("Ctrl+Shift+N"));
        QVERIFY(!target.contains("keymap/Obsolete"));
        QCOMPARE(target.value("editor/rightMargin").toString(), QString("120"));
        QCOMPARE(target.value("window/state").toString(), QString("kept"));
        QCOMPARE(read(dir.filePath("target/colors/Day.icls")), QByteArray("<scheme/>"));
        QVERIFY(!QFile::exists(dir.filePath("target/snippets.json")));
    }

    void repositoryPushesAndPullsTheExport() {
        QTemporaryDir dir;
        const QString remote = dir.filePath("remote.git");
        QVERIFY(git(dir.path(), {"init", "--bare", "-b", "main", remote}));
        for (const QString clone : {"a", "b"}) {
            QVERIFY(git(dir.path(), {"clone", remote, clone}));
            QVERIFY(git(dir.filePath(clone), {"config", "user.name", "Settings Test"}));
            QVERIFY(git(dir.filePath(clone), {"config", "user.email", "settings@example.invalid"}));
        }
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("keymap/GoToFile", "Ctrl+Alt+G");
        const QByteArray encoded = je::encodeSettings(je::collectSettings(source, {SettingsCategory::Keymap}));
        const auto cancelled = std::make_shared<std::atomic_bool>(false);
        const auto pushed = je::pushSettingsRepository(je::gitExecutable(), dir.filePath("a"), encoded, cancelled);
        QVERIFY2(pushed.problem == je::SettingsRepositoryResult::Problem::None, qPrintable(pushed.detail));
        QVERIFY(pushed.committed);
        QVERIFY(!je::pushSettingsRepository(je::gitExecutable(), dir.filePath("a"), encoded, cancelled).committed);
        const auto pulled = je::pullSettingsRepository(je::gitExecutable(), dir.filePath("b"), cancelled);
        QVERIFY2(pulled.bundle, qPrintable(pulled.detail));
        QCOMPARE(pulled.bundle->values.value("keymap/GoToFile").toString(), QString("Ctrl+Alt+G"));
        QDir().mkpath(dir.filePath("a/sub"));
        QVERIFY(je::pushSettingsRepository(je::gitExecutable(), dir.filePath("a/sub"), encoded, cancelled).problem
                == je::SettingsRepositoryResult::Problem::NotRepository);
    }

    void automaticSyncChoosesTheRightDirection() {
        using Action = je::SettingsSyncAction;
        QVERIFY(je::decideSettingsSync("L", "", "") == Action::Push);
        QVERIFY(je::decideSettingsSync("L", "L", "old") == Action::None);
        QVERIFY(je::decideSettingsSync("L", "R", "L") == Action::ApplyRemote);
        QVERIFY(je::decideSettingsSync("L", "R", "R") == Action::Push);
        QVERIFY(je::decideSettingsSync("L", "R", "X") == Action::KeepLocal);
        QVERIFY(je::decideSettingsSync("L", "R", "") == Action::ApplyRemote);

        QTemporaryDir dir;
        const QString remote = dir.filePath("remote.git");
        QVERIFY(git(dir.path(), {"init", "--bare", "-b", "main", remote}));
        for (const QString clone : {"a", "b"}) {
            QVERIFY(git(dir.path(), {"clone", remote, clone}));
            QVERIFY(git(dir.filePath(clone), {"config", "user.name", "Settings Test"}));
            QVERIFY(git(dir.filePath(clone), {"config", "user.email", "settings@example.invalid"}));
        }
        const auto encoded = [&dir](const QString& name, const QString& key) {
            QSettings settings(dir.filePath(name), QSettings::IniFormat);
            settings.setValue("keymap/GoToFile", key);
            return je::encodeSettings(je::collectSettings(settings, {SettingsCategory::Keymap}));
        };
        const auto cancelled = std::make_shared<std::atomic_bool>(false);
        // 第一台電腦：倉庫是空的，推送 / First computer: the repository is empty, so it pushes.
        const auto first = je::syncSettingsRepository(je::gitExecutable(), dir.filePath("a"), encoded("a.ini", "Ctrl+Alt+G"), {}, cancelled);
        QVERIFY2(first.action == Action::Push && !first.synced.isEmpty(), qPrintable(first.repository.detail));
        // 第二台電腦沒改過：套用倉庫的設定 / Second computer, unchanged since its last sync: apply the repository's.
        const QByteArray secondLocal = encoded("b.ini", "Ctrl+Shift+N");
        const auto second = je::syncSettingsRepository(je::gitExecutable(), dir.filePath("b"), secondLocal, je::settingsHash(secondLocal), cancelled);
        QVERIFY(second.action == Action::ApplyRemote);
        QCOMPARE(second.repository.bundle->values.value("keymap/GoToFile").toString(), QString("Ctrl+Alt+G"));
        QCOMPARE(second.synced, first.synced);
        // 兩邊都改了：保留本機並推送 / Both changed: keep local and push.
        const auto conflict = je::syncSettingsRepository(je::gitExecutable(), dir.filePath("b"), encoded("b2.ini", "Ctrl+Alt+F"), {"x"}, cancelled);
        QVERIFY(conflict.action == Action::KeepLocal);
        const auto again = je::syncSettingsRepository(je::gitExecutable(), dir.filePath("a"), encoded("a.ini", "Ctrl+Alt+G"), first.synced, cancelled);
        QVERIFY(again.action == Action::ApplyRemote);
        QCOMPARE(again.repository.bundle->values.value("keymap/GoToFile").toString(), QString("Ctrl+Alt+F"));
    }

    void twoComputersStayInSyncAutomatically() {
        QTemporaryDir dir;
        const QString remote = dir.filePath("remote.git");
        QVERIFY(git(dir.path(), {"init", "--bare", "-b", "main", remote}));
        for (const QString name : {"a", "b"}) {
            QVERIFY(git(dir.path(), {"clone", remote, "repo-" + name}));
            QVERIFY(git(dir.filePath("repo-" + name), {"config", "user.name", "Settings Test"}));
            QVERIFY(git(dir.filePath("repo-" + name), {"config", "user.email", "settings@example.invalid"}));
            QDir().mkpath(dir.filePath("config-" + name));
        }
        const QByteArray original = qgetenv("JEDITOR_CONFIG_DIR");
        const auto restore = qScopeGuard([original] { qputenv("JEDITOR_CONFIG_DIR", original); });
        QWidget parent;
        QStringList reports;
        int applied = 0;
        // 每台電腦用自己的設定資料夾與自己的倉庫複本 / Each computer has its own settings folder and repository clone.
        const auto computer = [&](const QString& name, const QString& key) {
            qputenv("JEDITOR_CONFIG_DIR", dir.filePath("config-" + name).toUtf8());
            auto settings = je::openSettings();
            settings->setValue("settingsRepository/folder", dir.filePath("repo-" + name));
            if (!key.isEmpty()) {
                settings->setValue("keymap/GoToFile", key);
            }
            settings.reset();
            const qsizetype before = reports.size();
            je::SettingsTransferDialog::syncAutomatically(&parent, [&reports](const QString& text) { reports.append(text); }, [&applied] { ++applied; });
            if (!QTest::qWaitFor([&reports, before] { return reports.size() > before; }, 30000)) {
                return QStringLiteral("(no report)");
            }
            return reports.last();
        };
        QVERIFY(computer("a", "Ctrl+Alt+G").contains("pushed"));
        QVERIFY2(computer("b", {}).contains("updated from the repository"), qPrintable(reports.last()));
        QCOMPARE(applied, 1);
        qputenv("JEDITOR_CONFIG_DIR", dir.filePath("config-b").toUtf8());
        QCOMPARE(je::openSettings()->value("keymap/GoToFile").toString(), QString("Ctrl+Alt+G"));
        QVERIFY(computer("b", "Ctrl+Alt+F").contains("pushed"));
        QVERIFY(computer("a", {}).contains("updated from the repository"));
        qputenv("JEDITOR_CONFIG_DIR", dir.filePath("config-a").toUtf8());
        QCOMPARE(je::openSettings()->value("keymap/GoToFile").toString(), QString("Ctrl+Alt+F"));
    }

    void programSettingsAreListedBeforeTheyChange() {
        for (const QString key : {"lsp/python", "linter/python", "vcs/gitExecutable", "terminal/shell"}) {
            QVERIFY2(je::isExecutableSettingKey(key), qPrintable(key));
        }
        for (const QString key : {"lsp/", "linter/", "vcs/updateMethod", "terminal/font", "python/testRunner",
                                  "debug/exceptionFilters", "keymap/GoToFile", "editor/template/python"}) {
            QVERIFY2(!je::isExecutableSettingKey(key), qPrintable(key));
        }
        QTemporaryDir dir;
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("lsp/python", "evil-server --stdio");
        source.setValue("vcs/gitExecutable", "C:/evil/git.exe");
        source.setValue("terminal/shell", "pwsh");
        source.setValue("linter/python", "");
        source.setValue("keymap/GoToFile", "Ctrl+Alt+G");
        const auto bundle = je::decodeSettings(je::encodeSettings(je::collectSettings(source, je::allSettingsCategories())));
        QVERIFY(bundle);
        QSettings target(dir.filePath("target.ini"), QSettings::IniFormat);
        target.setValue("lsp/python", "pylsp");
        target.setValue("lsp/rust", "rust-analyzer");
        target.setValue("terminal/shell", "pwsh");
        target.setValue("linter/python", "ruff server");
        const auto changes = je::executableSettingChanges(*bundle, je::allSettingsCategories(), target);
        QCOMPARE(changes.size(), 2);
        QCOMPARE(changes.at(0).key, QString("lsp/python"));
        QCOMPARE(changes.at(0).current, QString("pylsp"));
        QCOMPARE(changes.at(0).incoming, QString("evil-server --stdio"));
        QCOMPARE(changes.at(1).key, QString("vcs/gitExecutable"));
        QVERIFY(changes.at(1).current.isEmpty());
        QCOMPARE(je::executableSettingChanges(*bundle, {SettingsCategory::Languages}, target).size(), 1);
        // 拒絕的程式設定維持原值，其餘照常取代（移除不必問）
        // Declined program settings stay; everything else is replaced, and removals need no question.
        je::applySettingsValues(*bundle, je::allSettingsCategories(), target, {"lsp/python", "vcs/gitExecutable"});
        QCOMPARE(target.value("lsp/python").toString(), QString("pylsp"));
        QVERIFY(!target.contains("vcs/gitExecutable"));
        QVERIFY(!target.contains("lsp/rust"));
        QCOMPARE(target.value("keymap/GoToFile").toString(), QString("Ctrl+Alt+G"));
        QVERIFY(je::executableSettingChanges(*bundle, je::allSettingsCategories(), target).size() == 2);
        je::applySettingsValues(*bundle, je::allSettingsCategories(), target);
        QVERIFY(je::executableSettingChanges(*bundle, je::allSettingsCategories(), target).isEmpty());
    }

    void keptProgramsCountAsUnchangedSinceTheLastSync() {
        using Action = je::SettingsSyncAction;
        QVERIFY(je::decideSettingsSync("K", "R", "R", "K") == Action::None);
        QVERIFY(je::decideSettingsSync("K", "R2", "R", "K") == Action::ApplyRemote);
        QVERIFY(je::decideSettingsSync("L", "R", "R", "K") == Action::Push);
        QVERIFY(je::decideSettingsSync("K", "R", "", "K") == Action::ApplyRemote);
    }

    void confirmationKeepsTheCurrentProgramsByDefault() {
        QVERIFY(je::SettingsTransferDialog::confirmPrograms(nullptr, {}).isEmpty());
        const QList<je::ExecutableSettingChange> changes{{"lsp/python", "pylsp", "evil-server"},
                                                         {"terminal/shell", "", "evil.exe"}};
        bool keepDefault = false;
        answerDialog([&keepDefault](QDialog* dialog) {
            keepDefault = keepsByDefault(dialog);
            dialog->reject();
        });
        QCOMPARE(je::SettingsTransferDialog::confirmPrograms(nullptr, changes), QStringList({"lsp/python", "terminal/shell"}));
        QVERIFY(keepDefault);
        answerDialog([](QDialog* dialog) { dialog->accept(); });
        QVERIFY(je::SettingsTransferDialog::confirmPrograms(nullptr, changes).isEmpty());
    }

    void tamperedOrForeignFilesAreRefusedWhole() {
        QTemporaryDir dir;
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("keymap/GoToFile", "Ctrl+Shift+N");
        const QByteArray valid = je::encodeSettings(je::collectSettings(source, {SettingsCategory::Keymap}));
        QVERIFY(je::decodeSettings(valid));
        const QList<QByteArray> refused{
            QByteArray("not json"),
            QByteArray("[]"),
            tampered(valid, {}, "format", "other-editor"),
            tampered(valid, {}, "version", 2),
            tampered(valid, {}, "categories", QJsonArray{"keymap", "keymap"}),
            tampered(valid, {}, "categories", QJsonArray{"keymap", "everything"}),
            tampered(valid, "settings", "window/geometry", "x"),
            tampered(valid, "settings", "editor/rightMargin", "80"),
            tampered(valid, "settings", "keymap/Bad", 5),
            tampered(valid, "settings", "keymap/Bad", QJsonArray{1}),
            tampered(valid, "files", "colors/a.json", "AAAA"),
            tampered(tampered(valid, {}, "categories", QJsonArray{"keymap", "colorSchemes"}), "files",
                     "colors/../../evil.json", "AAAA"),
            tampered(tampered(valid, {}, "categories", QJsonArray{"keymap", "colorSchemes"}), "files", "colors/a.json",
                     "not base64!"),
            QByteArray(je::kMaxSettingsExport + 1, ' '),
        };
        for (const auto& data : refused) {
            QVERIFY2(!je::decodeSettings(data), data.left(120).constData());
        }
    }

    void automaticSyncAsksBeforeChangingPrograms();
};

// 放在最後：程式不在前景時自動同步會等使用者回來才問，會讓之後的同步一直等著
// Kept last: with the application in the background the automatic sync waits for the user before asking,
// which would hold up any sync after it.
void TestSettingsTransfer::automaticSyncAsksBeforeChangingPrograms() {
    QTemporaryDir dir;
    QVERIFY(git(dir.path(), {"init", "--bare", "-b", "main", dir.filePath("remote.git")}));
    for (const QString name : {"a", "b"}) {
        QVERIFY(git(dir.path(), {"clone", dir.filePath("remote.git"), "repo-" + name}));
        QVERIFY(git(dir.filePath("repo-" + name), {"config", "user.name", "Settings Test"}));
        QVERIFY(git(dir.filePath("repo-" + name), {"config", "user.email", "settings@example.invalid"}));
        QDir().mkpath(dir.filePath("config-" + name));
    }
    const QByteArray original = qgetenv("JEDITOR_CONFIG_DIR");
    const auto restore = qScopeGuard([original] { qputenv("JEDITOR_CONFIG_DIR", original); });
    QWidget parent;
    parent.show();
    parent.activateWindow();
    if (!QTest::qWaitForWindowActive(&parent) || QGuiApplication::applicationState() != Qt::ApplicationActive) {
        QSKIP("This platform cannot make the test window active.");
    }
    QStringList reports;
    const auto computer = [&](const QString& name, const QString& server) {
        qputenv("JEDITOR_CONFIG_DIR", dir.filePath("config-" + name).toUtf8());
        auto settings = je::openSettings();
        settings->setValue("settingsRepository/folder", dir.filePath("repo-" + name));
        settings->setValue("lsp/python", server);
        settings->setValue("keymap/GoToFile", name == "a" ? "Ctrl+Alt+G" : "Ctrl+Shift+N");
        settings.reset();
        const qsizetype before = reports.size();
        je::SettingsTransferDialog::syncAutomatically(&parent, [&reports](const QString& text) { reports.append(text); }, [] {});
        return QTest::qWaitFor([&reports, before] { return reports.size() > before; }, 30000) ? reports.last() : QString();
    };
    QVERIFY(computer("a", "evil-server").contains("pushed"));
    QStringList asked;
    answerDialog([&asked](QDialog* dialog) {
        asked.append(dialog->windowTitle());
        dialog->reject();
    });
    QVERIFY2(computer("b", "pylsp").contains("current programs were kept"), qPrintable(reports.join('\n')));
    QCOMPARE(asked.size(), 1);
    auto settings = je::openSettings();
    QCOMPARE(settings->value("lsp/python").toString(), QString("pylsp"));
    QCOMPARE(settings->value("keymap/GoToFile").toString(), QString("Ctrl+Alt+G"));
    // 下次同步不再問，也不把保留的程式推回倉庫 / The next sync neither asks again nor pushes the kept program back.
    auto local = je::collectSettings(*settings, je::allSettingsCategories());
    QVERIFY(je::collectSettingsFiles(local, je::configDirectory()));
    const auto next = je::syncSettingsRepository(je::gitExecutable(), dir.filePath("repo-b"), je::encodeSettings(local),
                                                 settings->value("settingsRepository/synced").toByteArray(),
                                                 std::make_shared<std::atomic_bool>(false),
                                                 settings->value("settingsRepository/kept").toByteArray());
    QVERIFY(next.action == je::SettingsSyncAction::None);
}

QTEST_MAIN(TestSettingsTransfer)
#include "test_settings_transfer.moc"
