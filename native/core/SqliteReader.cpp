#include "core/SqliteReader.h"

#include <QFileInfo>
#include <QLibrary>
#include <QUrl>

#include <optional>

namespace je {

namespace {

constexpr int kOk = 0;
constexpr int kRow = 100;
constexpr int kDone = 101;
constexpr int kNull = 5;
constexpr int kOpenReadOnly = 0x1;
constexpr int kOpenUri = 0x40;
constexpr int kOpenNoMutex = 0x8000;
constexpr int kBusyMs = 200;

/// 用到的 SQLite 函式；介面多年來沒有變過 / The functions of SQLite in use, whose interface has been stable for many years.
struct Api {
    int (*open)(const char*, void**, int, const char*);
    int (*close)(void*);
    int (*busyTimeout)(void*, int);
    int (*prepare)(void*, const char*, int, void**, const char**);
    int (*bindInteger)(void*, int, qint64);
    int (*bindText)(void*, int, const char*, int, void (*)(void*));
    int (*step)(void*);
    int (*finalize)(void*);
    qint64 (*columnInteger)(void*, int);
    double (*columnReal)(void*, int);
    const void* (*columnBlob)(void*, int);
    int (*columnBytes)(void*, int);
    int (*columnType)(void*, int);
};

template <typename Function>
bool find(QLibrary& library, const char* name, Function& function) {
    function = reinterpret_cast<Function>(library.resolve(name));
    return function != nullptr;
}

std::optional<Api> loadApi() {
#if defined(Q_OS_WIN)
    QLibrary library(QStringLiteral("winsqlite3"));
#elif defined(Q_OS_MACOS)
    QLibrary library(QStringLiteral("/usr/lib/libsqlite3.dylib"));
#else
    // 沒有開發套件的系統只有帶版本號的檔案 / A system without the development package has only the file with the version number.
    QLibrary library(QStringLiteral("sqlite3"), 0);
#endif
    Api api{};
    const bool complete = library.load() && find(library, "sqlite3_open_v2", api.open) && find(library, "sqlite3_close", api.close)
                          && find(library, "sqlite3_busy_timeout", api.busyTimeout) && find(library, "sqlite3_prepare_v2", api.prepare)
                          && find(library, "sqlite3_bind_int64", api.bindInteger) && find(library, "sqlite3_bind_text", api.bindText)
                          && find(library, "sqlite3_step", api.step) && find(library, "sqlite3_finalize", api.finalize)
                          && find(library, "sqlite3_column_int64", api.columnInteger) && find(library, "sqlite3_column_double", api.columnReal)
                          && find(library, "sqlite3_column_blob", api.columnBlob) && find(library, "sqlite3_column_bytes", api.columnBytes)
                          && find(library, "sqlite3_column_type", api.columnType);
    return complete ? std::optional(api) : std::nullopt;
}

const Api* sqlite() {
    static const std::optional<Api> api = loadApi();
    return api ? &*api : nullptr;
}

}  // namespace

bool SqliteReader::isAvailable() {
    return sqlite() != nullptr;
}

SqliteReader::SqliteReader(const QString& path) {
    if (sqlite() == nullptr || !QFileInfo::exists(path)) {
        return;
    }
    // 只有 WAL 模式的讀取不會擋到寫入。其他模式不鎖定、直接讀，免得代理剛好寫不進去；剛好讀到一半的內容，下次檔案變了會重讀
    // Only in WAL mode do readers never hold up a writer. Otherwise it reads without any lock, so that the agent never fails to write. What was
    // caught halfway is read again, since the file has changed by then.
    const bool hasLog = QFileInfo(path + QStringLiteral("-wal")).size() > 0;
    const QByteArray uri = QUrl::fromLocalFile(path).toEncoded() + (hasLog ? "?mode=ro" : "?mode=ro&immutable=1");
    if (sqlite()->open(uri.constData(), &database_, kOpenReadOnly | kOpenUri | kOpenNoMutex, nullptr) != kOk) {
        sqlite()->close(database_);
        database_ = nullptr;
        return;
    }
    sqlite()->busyTimeout(database_, kBusyMs);
}

SqliteReader::~SqliteReader() {
    if (database_ != nullptr) {
        sqlite()->close(database_);
    }
}

bool SqliteReader::query(const char* sql, const QList<QVariant>& values, const std::function<void(const Row&)>& use) const {
    void* statement = nullptr;
    if (database_ == nullptr || sqlite()->prepare(database_, sql, -1, &statement, nullptr) != kOk) {
        return false;
    }
    QList<QByteArray> texts;
    texts.reserve(values.size());
    for (qsizetype i = 0; i < values.size(); ++i) {
        const int place = static_cast<int>(i) + 1;
        if (values.at(i).typeId() == QMetaType::QString) {
            // 沒有給釋放函式：文字由 texts 保管到查完 / No function to release it: texts keeps the text until the query is over.
            const QByteArray& text = texts.emplaceBack(values.at(i).toString().toUtf8());
            sqlite()->bindText(statement, place, text.constData(), static_cast<int>(text.size()), nullptr);
        } else {
            sqlite()->bindInteger(statement, place, values.at(i).toLongLong());
        }
    }
    int result = sqlite()->step(statement);
    for (; result == kRow; result = sqlite()->step(statement)) {
        use(Row(statement));
    }
    sqlite()->finalize(statement);
    return result == kDone;
}

qint64 SqliteReader::Row::integer(int column) const {
    return sqlite()->columnInteger(statement_, column);
}

double SqliteReader::Row::real(int column) const {
    return sqlite()->columnReal(statement_, column);
}

QByteArray SqliteReader::Row::blob(int column) const {
    const void* const data = sqlite()->columnBlob(statement_, column);
    return data == nullptr ? QByteArray() : QByteArray(static_cast<const char*>(data), sqlite()->columnBytes(statement_, column));
}

bool SqliteReader::Row::isNull(int column) const {
    return sqlite()->columnType(statement_, column) == kNull;
}

}  // namespace je
