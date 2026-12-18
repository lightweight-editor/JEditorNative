#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>

class QProcess;

namespace je {

// 連線設定不含密碼，密碼只傳入單次請求的 stdin。
// A profile cannot hold a password. Only a request's stdin carries it.
struct DatabaseSource {
    enum class Driver { SQLite, PostgreSQL, MySQL };
    static constexpr int kPostgresPort = 5432;
    static constexpr int kMySqlPort = 3306;
    QString name;
    Driver driver = Driver::SQLite;
    QString database;
    QString host;
    int port = kPostgresPort;
    QString user;
    bool valid() const;
    bool operator==(const DatabaseSource&) const = default;
};

// 設定與輔助程式使用的驅動程式名稱、顯示名稱與預設連接埠。
// The driver's name in settings and the helper, its display name and its default port.
QString databaseDriverKey(DatabaseSource::Driver driver);
QString databaseDriverTitle(DatabaseSource::Driver driver);
int databaseDefaultPort(DatabaseSource::Driver driver);

QList<DatabaseSource> databaseSources();
void saveDatabaseSources(const QList<DatabaseSource>& sources);

struct DatabaseRequest {
    enum class Operation { Catalog, Create, Describe, Browse, Query, Commit, Schema };
    Operation operation = Operation::Catalog;
    QString schema;
    QString table;
    QString sql;
};

struct DatabaseResult {
    QStringList columns;
    QList<QStringList> rows;
    QString error;
    qint64 affected = -1;
    bool truncated = false;
};

// 匯出在工作執行緒執行，成功時回傳空字串 / Run on a worker thread. Empty means success.
QString exportDatabaseCsv(const QString& path, const DatabaseResult& result);

// 每個主控台各有一個工作，關閉或更換來源後不顯示舊結果。
// Each console has its own job. Closing or switching sources invalidates old results.
class DatabaseRunner : public QObject {
    Q_OBJECT
public:
    explicit DatabaseRunner(QObject* parent = nullptr);
    ~DatabaseRunner() override;
    void start(const QString& python, const DatabaseSource& source, const DatabaseRequest& request, const QString& password);
    void cancel();

signals:
    void finished(const je::DatabaseResult& result);

private:
    void decode(QByteArray bytes);
    void fail(const QString& message);
    QPointer<QProcess> process_;
    quint64 generation_ = 0;
};

}  // namespace je
