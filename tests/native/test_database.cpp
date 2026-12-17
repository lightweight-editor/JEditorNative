#include "core/Database.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/DatabasePanel.h"

#include <QComboBox>
#include <QFile>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

je::DatabaseSource sqlite(const QString& filename) {
    je::DatabaseSource source;
    source.name = QStringLiteral("Test");
    source.database = filename;
    return source;
}

}  // namespace

class TestDatabase : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QVERIFY(sandbox_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", sandbox_.path().toUtf8());
    }

    void profilesPersistOnlyConnectionFields() {
        auto local = sqlite(sandbox_.filePath("local.db"));
        auto remote = local;
        remote.name = QStringLiteral("Warehouse");
        remote.driver = je::DatabaseSource::Driver::PostgreSQL;
        remote.host = QStringLiteral("localhost");
        remote.database = QStringLiteral("metrics");
        remote.user = QStringLiteral("reader");
        QVERIFY(remote.valid());
        auto invalid = remote;
        invalid.database = QStringLiteral("postgresql://user@example.test/metrics");
        QVERIFY(!invalid.valid());
        je::saveDatabaseSources({local, remote, invalid});
        const auto sources = je::databaseSources();
        QCOMPARE(sources.size(), 2);
        QVERIFY(sources.at(0) == local);
        QVERIFY(sources.at(1) == remote);
        const auto bytes = je::openSettings()->value(je::settings_keys::kDatabaseSources).toByteArray();
        QVERIFY(!bytes.contains("password"));
        QVERIFY(!bytes.contains("example.test"));
    }

    void csvQuotesAndEscapesUntrustedText() {
        je::DatabaseResult result;
        result.columns = {"label", "value"};
        result.rows.append(QStringList{"x,\"y\"\nz", "-4"});
        result.rows.append(QStringList{"=1+1", QString()});
        const QString target = sandbox_.filePath("test.csv");
        QVERIFY(je::exportDatabaseCsv(target, result).isEmpty());
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("\xEF\xBB\xBF\"label\",\"value\"\r\n\"x,\"\"y\"\"\nz\",\"-4\"\r\n\"'=1+1\",\"\"\r\n"));
    }

    void independentConsolesCancelAndRestartWithoutStaleResults() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo(python).isFile());
        const auto local = sqlite(sandbox_.filePath("unit.db"));
        QFile file(local.database);
        QVERIFY(file.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        file.close();
        je::saveDatabaseSources({local});
        je::DatabasePanel panel([python] { return python; });
        auto* add = qobject_cast<QPushButton*>(panel.cornerWidget());
        QVERIFY(add);
        add->click();
        QCOMPARE(panel.count(), 2);
        auto* a = qobject_cast<je::DatabaseConsole*>(panel.widget(0));
        auto* b = qobject_cast<je::DatabaseConsole*>(panel.widget(1));
        QVERIFY(a && b);
        const auto submit = [](je::DatabaseConsole* console, const QString& sql) {
            console->findChild<je::CodeEditor*>("databaseSql")->setPlainText(sql);
            console->findChild<QPushButton*>("databaseRun")->click();
        };
        const auto firstValue = [](je::DatabaseConsole* console) {
            const auto* model = console->findChild<QTableView*>("databaseResults")->model();
            return model->index(0, 0).data().toString();
        };
        submit(a, "WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i + 1 FROM seq) SELECT sum(i) FROM seq");
        submit(b, "SELECT 'β'");
        QVERIFY(a->busy() && b->busy());
        a->findChild<QPushButton*>("databaseStop")->click();
        QVERIFY(!a->busy());
        submit(a, "SELECT 42");
        QTRY_VERIFY_WITH_TIMEOUT(!b->busy() && !a->busy(), kTimeoutMs);
        QCOMPARE(firstValue(b), QString("β"));
        QCOMPARE(firstValue(a), QString("42"));
        je::saveDatabaseSources({});
        panel.refreshSources();
        QVERIFY(firstValue(a).isEmpty());
        QVERIFY(!a->findChild<QPushButton*>("databaseRun")->isEnabled());
    }

private:
    QTemporaryDir sandbox_;
};

QTEST_MAIN(TestDatabase)
#include "test_database.moc"
