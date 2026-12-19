#include "core/Database.h"

#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <iterator>

// 靜態函式庫裡的資源需要明確註冊 / Register the resource in the static library explicitly.
static QString databaseScript() {
    Q_INIT_RESOURCE(database);
    QFile file(QStringLiteral(":/database/DatabaseBridge.py"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

namespace je {

namespace {

using Driver = DatabaseSource::Driver;
using Operation = DatabaseRequest::Operation;

constexpr Driver kDrivers[] = {Driver::SQLite, Driver::PostgreSQL, Driver::MySQL};

QJsonObject sourceObject(const DatabaseSource& source) {
    QJsonObject result{
        {"driver", databaseDriverKey(source.driver)}, {"name", source.name}, {"database", source.database}};
    if (source.driver != Driver::SQLite) {
        result.insert("host", source.host);
        result.insert("port", source.port);
        result.insert("user", source.user);
    }
    return result;
}

QString operationName(Operation operation) {
    switch (operation) {
    case Operation::Catalog: return QStringLiteral("catalog");
    case Operation::Create: return QStringLiteral("create");
    case Operation::Describe: return QStringLiteral("describe");
    case Operation::Browse: return QStringLiteral("browse");
    case Operation::Query: return QStringLiteral("query");
    case Operation::Commit: return QStringLiteral("commit");
    case Operation::Schema: return QStringLiteral("schema");
    }
    return {};
}

DatabaseResult parseResponse(const QByteArray& bytes) {
    const auto json = QJsonDocument::fromJson(bytes).object();
    DatabaseResult result;
    result.error = json.value("error").toString();
    if (!result.error.isEmpty()) {
        return result;
    }
    if (!json.value("rows").isArray() || !json.value("columns").isArray()) {
        result.error = DatabaseRunner::tr("Invalid database response.");
        return result;
    }
    result.affected = json.value("affected").toInteger(-1);
    result.truncated = json.value("truncated").toBool();
    for (const auto& field : json.value("columns").toArray()) {
        result.columns.append(field.toString());
    }
    for (const auto& row : json.value("rows").toArray()) {
        QStringList cells;
        for (const auto& value : row.toArray()) {
            cells.append(value.isNull() ? QString() : value.toString());
        }
        if (cells.size() != result.columns.size()) {
            result.error = DatabaseRunner::tr("Invalid database response.");
            return result;
        }
        result.rows.append(cells);
    }
    return result;
}

QByteArray csvLine(const QStringList& cells) {
    QByteArray line;
    for (const auto& text : cells) {
        if (!line.isEmpty()) {
            line += ',';
        }
        line += '"';
        // 試算表會把部分文字判定成公式，負數仍保留數值。
        // Spreadsheet readers may treat text as formulas. Keep signed numbers numeric.
        const auto trimmed = text.trimmed();
        if (!trimmed.isEmpty() && QStringLiteral("=+-@").contains(trimmed.front())) {
            bool number = false;
            (void)trimmed.toDouble(&number);
            if (!number) {
                line += '\'';
            }
        }
        line += text.toUtf8().replace("\"", "\"\"");
        line += '"';
    }
    return line + "\r\n";
}

}  // namespace

QString databaseDriverKey(Driver driver) {
    switch (driver) {
    case Driver::SQLite: return QStringLiteral("sqlite");
    case Driver::PostgreSQL: return QStringLiteral("postgresql");
    case Driver::MySQL: return QStringLiteral("mysql");
    }
    return {};
}

QString databaseDriverTitle(Driver driver) {
    switch (driver) {
    case Driver::SQLite: return QStringLiteral("SQLite");
    case Driver::PostgreSQL: return QStringLiteral("PostgreSQL");
    case Driver::MySQL: return QStringLiteral("MySQL / MariaDB");
    }
    return {};
}

int databaseDefaultPort(Driver driver) {
    return driver == Driver::MySQL ? DatabaseSource::kMySqlPort : DatabaseSource::kPostgresPort;
}

bool DatabaseSource::valid() const {
    if (name.trimmed().isEmpty() || database.trimmed().isEmpty()) {
        return false;
    }
    if (driver == Driver::SQLite) {
        return QDir::isAbsolutePath(database);
    }
    constexpr int kMaxPort = 65535;
    return !host.trimmed().isEmpty() && !host.contains(u',') && !host.contains(u'@') && !host.contains(u'/')
           && !host.contains(u'=') && !database.contains(u'=') && !database.contains("://")
           && !user.trimmed().isEmpty() && port > 0 && port <= kMaxPort;
}

QList<DatabaseSource> databaseSources() {
    const auto bytes = openSettings()->value(settings_keys::kDatabaseSources).toByteArray();
    QList<DatabaseSource> sources;
    for (const auto& value : QJsonDocument::fromJson(bytes).array()) {
        const auto item = value.toObject();
        DatabaseSource source;
        source.name = item.value("name").toString();
        source.database = item.value("database").toString();
        const QString key = item.value("driver").toString();
        const auto* driver = std::find_if(std::cbegin(kDrivers), std::cend(kDrivers),
                                          [&key](Driver candidate) { return databaseDriverKey(candidate) == key; });
        if (driver == std::cend(kDrivers)) {
            continue;
        }
        source.driver = *driver;
        if (source.driver != Driver::SQLite) {
            source.host = item.value("host").toString();
            source.port = item.value("port").toInt();
            source.user = item.value("user").toString();
        }
        if (source.valid()) {
            sources.append(source);
        }
    }
    return sources;
}

void saveDatabaseSources(const QList<DatabaseSource>& sources) {
    QJsonArray profiles;
    for (const auto& source : sources) {
        if (source.valid()) {
            profiles.append(sourceObject(source));
        }
    }
    openSettings()->setValue(settings_keys::kDatabaseSources, QJsonDocument(profiles).toJson(QJsonDocument::Compact));
}

QString exportDatabaseCsv(const QString& path, const DatabaseResult& result) {
    QSaveFile file(path);
    const auto write = [&file](const QByteArray& line) { return file.write(line) == line.size(); };
    if (!file.open(QIODevice::WriteOnly) || !write("\xEF\xBB\xBF" + csvLine(result.columns))) {
        return file.errorString();
    }
    for (const auto& row : result.rows) {
        if (!write(csvLine(row))) {
            return file.errorString();
        }
    }
    return file.commit() ? QString() : file.errorString();
}

DatabaseRunner::DatabaseRunner(QObject* parent) : QObject(parent) {}

DatabaseRunner::~DatabaseRunner() {
    cancel();
}

void DatabaseRunner::start(const QString& python, const DatabaseSource& source, const DatabaseRequest& request,
                           const QString& password) {
    cancel();
    if (python.isEmpty()) {
        fail(tr("Select a Python interpreter in Settings."));
        return;
    }
    static const QString script = databaseScript();
    if (!source.valid() || script.isEmpty()) {
        fail(tr("Check the database source settings."));
        return;
    }
    QJsonObject input{{"source", sourceObject(source)}, {"operation", operationName(request.operation)},
                      {"schema", request.schema}, {"table", request.table}, {"sql", request.sql}};
    if (source.driver != Driver::SQLite) {
        input.insert("password", password);
    }
    // 取消後子程序靠自身的訊號清理，不在關閉分頁時等待程序解構。
    // Let the child reap itself after cancellation so closing a tab never waits in the process destructor.
    auto* process = new QProcess;
    process_ = process;
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process_.clear();
            fail(process->errorString());
        }
    });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process_.clear();
        if (status != QProcess::NormalExit || code != 0) {
            fail(tr("The database helper stopped. Check your Python interpreter."));
            return;
        }
        decode(process->readAllStandardOutput());
    });
    process->start(python, {QStringLiteral("-I"), QStringLiteral("-c"), script});
    process->write(QJsonDocument(input).toJson(QJsonDocument::Compact));
    process->closeWriteChannel();
}

void DatabaseRunner::cancel() {
    ++generation_;
    if (process_) {
        process_->disconnect(this);
        process_->kill();
        process_.clear();
    }
}

void DatabaseRunner::fail(const QString& message) {
    DatabaseResult result;
    result.error = message;
    emit finished(result);
}

void DatabaseRunner::decode(QByteArray bytes) {
    auto* watcher = new QFutureWatcher<DatabaseResult>(this);
    connect(watcher, &QFutureWatcher<DatabaseResult>::finished, this, [this, watcher, generation = generation_] {
        watcher->deleteLater();
        if (generation_ == generation) {
            emit finished(watcher->result());
        }
    });
    watcher->setFuture(QtConcurrent::run(parseResponse, std::move(bytes)));
}

}  // namespace je
