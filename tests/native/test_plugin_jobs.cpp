#include "core/BackgroundTasks.h"
#include "core/LanguageRegistry.h"
#include "core/PluginFiles.h"
#include "core/PluginRegistry.h"
#include "ui/PluginCommands.h"
#include "ui/PluginJobs.h"
#include "ui/PluginMarketplaceWidget.h"
#include "core/Settings.h"
#include "ui/PluginSettingsPages.h"

#include <QAbstractItemModelTester>
#include <QDir>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QTableView>
#include <QUrl>
#include <QFile>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTreeWidget>
#include <QtTest>

namespace {

void writeFile(const QString& path, const QByteArray& bytes) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

}  // namespace

class TestPluginJobs : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void reenableLanguageInBackgroundAndPublishAfterTheSettingsPageCloses() {
        writeFile(config_.filePath("plugins/demo/plugin.json"),
                  R"({"id":"demo","name":"Demo","languages":[{"id":"demo","extensions":["demo"]}]})");
        je::PluginRegistry::setDisabledIds({"demo"});
        je::PluginRegistry::instance().reload();
        QVERIFY(!je::PluginRegistry::instance().plugin("demo"));
        QSignalSpy changed(&je::PluginEvents::instance(), &je::PluginEvents::pluginsChanged);
        const auto gate = std::make_shared<QSemaphore>();
        je::pluginFilePool()->start([gate] { gate->tryAcquire(1, 15000); });
        const auto guard = qScopeGuard([gate] { gate->release(); });
        {
            je::PluginsSettingsPage page;
            QList<QTreeWidgetItem*> demo;
            for (auto* list : page.findChildren<QTreeWidget*>()) {
                demo.append(list->findItems("Demo", Qt::MatchExactly));
            }
            QCOMPARE(demo.size(), 1);
            QCOMPARE(demo.first()->checkState(0), Qt::Unchecked);
            demo.first()->setCheckState(0, Qt::Checked);
            page.apply();
            QCOMPARE(changed.size(), 0);
            QCOMPARE(je::BackgroundTasks::instance().active().size(), 1);
        }
        gate->release();
        QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 1, 5000);
        QVERIFY(changed.first().first().toBool());
        QVERIFY(je::PluginRegistry::instance().plugin("demo"));
        QVERIFY(je::PluginRegistry::disabledIds().isEmpty());
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void queueCancellationDoesNotMutateDiskAndCommittedRequestsRemainVisible() {
        QTemporaryDir source;
        writeFile(source.filePath("tools/plugin.json"), R"({"id":"tools","name":"Tools"})");
        const je::MarketplaceEntry entry{"tools", "Tools", "1.0", "tools"};
        const je::MarketplaceChange install{je::MarketplaceChange::Action::Install, source.path(), {entry}};
        const auto gate = std::make_shared<QSemaphore>();
        je::pluginFilePool()->start([gate] { gate->tryAcquire(1, 15000); });
        const auto guard = qScopeGuard([gate] { gate->release(); });
        std::optional<je::PluginReport> report;
        je::runPluginChange(this, install, [&report](const auto& value) { report = value; });
        auto& tasks = je::BackgroundTasks::instance();
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        gate->release();
        QTRY_VERIFY(report);
        QVERIFY(report->cancelled);
        QVERIFY(report->changed.isEmpty());
        QVERIFY(!QFile::exists(config_.filePath("plugins/tools/plugin.json")));
        QSignalSpy changed(&je::PluginEvents::instance(), &je::PluginEvents::pluginsChanged);
        auto* observer = new QObject(this);
        je::runPluginChange(observer, install, [](const auto&) { QFAIL("dead observer received an update"); });
        delete observer;
        const je::MarketplaceChange remove{je::MarketplaceChange::Action::Remove, {}, {entry}};
        report.reset();
        je::runPluginChange(this, remove, [&report](const auto& value) { report = value; });
        QTRY_VERIFY(report);
        QCOMPARE(report->changed, QStringList{"Tools"});
        QCOMPARE(changed.size(), 2);
        QVERIFY(!je::PluginRegistry::instance().plugin("tools"));
        QVERIFY(!QFile::exists(config_.filePath("plugins/tools/plugin.json")));
        QVERIFY(tasks.active().isEmpty());
    }

    void localFolderIsProbedBeforeConfirmationAndRecheckedOnCommit() {
        QTemporaryDir source;
        writeFile(source.filePath("plugin.json"), R"({"id":"manual"})");
        std::optional<je::PluginInstallPlan> plan;
        je::inspectPluginFolder(this, source.path(), [&plan](const auto& value, const auto&) { plan = value; });
        QVERIFY(!plan);
        QTRY_VERIFY(plan);
        writeFile(source.filePath("plugin.json"), R"({"id":"changed"})");
        std::optional<je::PluginReport> report;
        je::runPluginChange(this, *plan, [&report](const auto& value) { report = value; });
        QTRY_VERIFY(report);
        QVERIFY(!report->failures.isEmpty());
        QVERIFY(!QFile::exists(config_.filePath("plugins/manual/plugin.json")));
        QVERIFY(!QFile::exists(config_.filePath("plugins/changed/plugin.json")));
    }

    void marketplaceFilterInstallsTheVisibleRowFromALocalRepository() {
        QTemporaryDir repository;
        const QString root = repository.path();
        writeFile(repository.filePath("index.json"), R"j({"plugins":[
            {"id":"unused","name":"Unused","path":"none"},
            {"id":"example","name":"Visible","path":"entry","tags":["Demo"]}
        ]})j");
        writeFile(repository.filePath("entry/plugin.json"), R"({"id":"example","version":"2.0"})");
        QCOMPARE(QProcess::execute("git", {"-C", root, "init", "-q"}), 0);
        QCOMPARE(QProcess::execute("git", {"-C", root, "add", "."}), 0);
        QCOMPARE(QProcess::execute("git", {"-C", root, "-c", "user.name=test", "-c", "user.email=test@example.com",
                                            "commit", "-q", "-m", "fixture"}), 0);
        je::openSettings()->setValue(je::PluginMarketplaceWidget::kRepositoryKey, QUrl::fromLocalFile(root).toString());
        je::PluginMarketplaceWidget widget;
        auto* table = widget.findChild<QTableView*>();
        QVERIFY(table);
        QAbstractItemModelTester check(table->model());
        widget.show();
        QTRY_COMPARE_WITH_TIMEOUT(table->model()->rowCount(), 2, 20000);
        for (auto* edit : widget.findChildren<QLineEdit*>()) {
            if (!edit->placeholderText().isEmpty()) {
                edit->setText("demo");
            }
        }
        QCOMPARE(table->model()->rowCount(), 1);
        QCOMPARE(table->model()->index(0, 0).data().toString(), QString("Visible"));
        table->selectRow(0);
        for (auto* button : widget.findChildren<QPushButton*>()) {
            if (button->text() == "Install / Update") {
                button->click();
            }
        }
        QTRY_COMPARE_WITH_TIMEOUT(table->model()->index(0, 1).data().toString(), QString("2.0"), 5000);
        QVERIFY(je::PluginRegistry::instance().plugin("example"));
        QVERIFY(!je::PluginRegistry::instance().plugin("unused"));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestPluginJobs)
#include "test_plugin_jobs.moc"
