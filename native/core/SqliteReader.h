#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QVariant>

#include <functional>

namespace je {

/// 唯讀查詢別的程式的 SQLite 資料庫。用作業系統自己帶的 SQLite，需要時才載入，所以不必多帶一份；沒有它的系統就查不到。
/// Queries another program's SQLite database without ever writing to it. It uses the operating system's own SQLite, loaded when it is first
/// needed, so none is shipped. On a system without one nothing is found.
class SqliteReader {
public:
    class Row {
    public:
        explicit Row(void* statement) : statement_(statement) {}
        qint64 integer(int column) const;
        double real(int column) const;
        QByteArray blob(int column) const;
        QString text(int column) const { return QString::fromUtf8(blob(column)); }
        bool isNull(int column) const;

    private:
        void* statement_;
    };

    static bool isAvailable();

    explicit SqliteReader(const QString& path);
    ~SqliteReader();
    SqliteReader(const SqliteReader&) = delete;
    SqliteReader& operator=(const SqliteReader&) = delete;

    /// 依序帶入 ?1、?2…，只能是整數或文字。 / Fills in ?1, ?2 and so on, each a whole number or a text.
    /// @return 資料表或欄位不存在、讀到一半出錯時是 false / False when a table or column is missing, or when reading stopped with an error.
    bool query(const char* sql, const QList<QVariant>& values, const std::function<void(const Row&)>& use) const;

private:
    void* database_ = nullptr;
};

}  // namespace je
