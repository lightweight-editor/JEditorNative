#include "core/Database.h"
#include "core/JsonTranslator.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/DatabaseDiagram.h"
#include "ui/DatabasePanel.h"
#include "ui/DatabaseSettingsPage.h"
#include "ui/DiagramPanel.h"

#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QMenu>
#include <QProcess>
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

    // 「Diagram」在這裡是資料表的關聯圖，不是類別圖；譯文要登記在按鈕所屬的類別
    // "Diagram" here means the tables' relations, not a class diagram; the translation is keyed by the button's class.
    void diagramButtonHasItsOwnTranslation() {
        Q_INIT_RESOURCE(i18n);
        je::JsonTranslator translator;
        QVERIFY(translator.loadFile(QStringLiteral(":/i18n/zh_TW.json")));
        QVERIFY(QCoreApplication::installTranslator(&translator));
        je::DatabasePanel panel([] { return QString(); });
        QCOMPARE(panel.findChild<QPushButton*>("databaseDiagramButton")->text(), QString("實體關聯圖"));
        QCoreApplication::removeTranslator(&translator);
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
        auto maria = remote;
        maria.name = QStringLiteral("Shop");
        maria.driver = je::DatabaseSource::Driver::MySQL;
        maria.port = je::databaseDefaultPort(maria.driver);
        QCOMPARE(maria.port, 3306);
        je::saveDatabaseSources({local, remote, invalid, maria});
        const auto sources = je::databaseSources();
        QCOMPARE(sources.size(), 3);
        QVERIFY(sources.at(0) == local);
        QVERIFY(sources.at(1) == remote);
        QVERIFY(sources.at(2) == maria);
        const auto bytes = je::openSettings()->value(je::settings_keys::kDatabaseSources).toByteArray();
        QVERIFY(!bytes.contains("password"));
        QVERIFY(!bytes.contains("example.test"));
        QVERIFY(bytes.contains("\"driver\":\"mysql\""));
        je::saveDatabaseSources({});
    }

    void settingsOfferEveryDriver() {
        je::DatabaseSettingsPage page;
        auto* add = page.findChild<QPushButton*>("databaseAddSource");
        QVERIFY(add && add->menu());
        QStringList titles;
        for (const auto* action : add->menu()->actions()) {
            titles.append(action->text());
        }
        QCOMPARE(titles, QStringList({"SQLite…", "PostgreSQL…", "MySQL / MariaDB…"}));
        QCOMPARE(je::databaseDriverKey(je::DatabaseSource::Driver::MySQL), QString("mysql"));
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
        auto* add = qobject_cast<QAbstractButton*>(panel.cornerWidget());
        QVERIFY(add);
        QCOMPARE(add->accessibleName(), QString("New Console"));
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

    void schemaRowsBecomeAnEntityRelationshipDiagram() {
        je::DatabaseResult schema;
        schema.rows = {{"authors", "id", "INTEGER", "1", "", ""},
                       {"authors", "name", "TEXT", "0", "", ""},
                       {"books", "id", "INTEGER", "1", "", ""},
                       {"books", "author_id", "INTEGER", "0", "authors", "id"},
                       {"books", "author_id", "INTEGER", "0", "authors", "id"},
                       {"books", "shelf", "INTEGER", "0", "archive.shelves", ""},
                       {"books", "parent", "INTEGER", "0", "books", "id"},
                       {"short"}};
        const auto diagram = je::databaseDiagram(schema);
        QCOMPARE(diagram.classes.size(), 3);
        QCOMPARE(diagram.classes.at(0).fields, QStringList({"id: INTEGER (PK)", "name: TEXT"}));
        QCOMPARE(diagram.classes.at(1).methods.first(), QString("author_id → authors.id"));
        QVERIFY(diagram.classes.at(2).file.isEmpty());
        QCOMPARE(diagram.classes.at(2).name, QString("archive.shelves"));
        QCOMPARE(diagram.edges, (QList<std::pair<int, int>>{{1, 0}, {1, 2}}));
    }

    void diagramButtonDrawsTheSqliteSchema() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo(python).isFile());
        const auto local = sqlite(sandbox_.filePath("library.db"));
        QProcess create;
        create.start(python, {"-c", "import sqlite3, sys; db = sqlite3.connect(sys.argv[1]); db.executescript("
                              "'create table authors(id integer primary key, name text);"
                              "create table books(id integer primary key, author_id integer references authors(id));'); "
                              "db.commit()",
                              local.database});
        QVERIFY(create.waitForFinished(kTimeoutMs) && create.exitCode() == 0);
        je::saveDatabaseSources({local});
        je::DatabasePanel panel([python] { return python; });
        auto* console = qobject_cast<je::DatabaseConsole*>(panel.widget(0));
        QVERIFY(console);
        console->findChild<QPushButton*>("databaseDiagramButton")->click();
        QTRY_VERIFY_WITH_TIMEOUT(console->findChild<je::DiagramCanvas*>("databaseDiagram"), kTimeoutMs);
        auto* canvas = console->findChild<je::DiagramCanvas*>("databaseDiagram");
        QVERIFY(canvas->boxOf(0).bottom() < canvas->boxOf(1).top());
        QVERIFY(!canvas->render().isNull());
        je::saveDatabaseSources({});
    }

private:
    QTemporaryDir sandbox_;
};

QTEST_MAIN(TestDatabase)
#include "test_database.moc"
