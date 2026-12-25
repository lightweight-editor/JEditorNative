#pragma once

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QString>

/// 可以寫入的連線，扮演代理 / A connection that can write, playing the agent.
class Writer {
public:
    explicit Writer(const QString& path) {
#if defined(Q_OS_WIN)
        library_.setFileName("winsqlite3");
#elif defined(Q_OS_MACOS)
        library_.setFileName("/usr/lib/libsqlite3.dylib");
#else
        library_.setFileNameAndVersion("sqlite3", 0);
#endif
        QDir().mkpath(QFileInfo(path).absolutePath());
        reinterpret_cast<int (*)(const char*, void**)>(library_.resolve("sqlite3_open"))(path.toUtf8().constData(), &database_);
    }
    ~Writer() { reinterpret_cast<int (*)(void*)>(library_.resolve("sqlite3_close"))(database_); }
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    bool run(const QByteArray& sql) {
        using Exec = int (*)(void*, const char*, void*, void*, char**);
        return reinterpret_cast<Exec>(library_.resolve("sqlite3_exec"))(database_, sql.constData(), nullptr, nullptr, nullptr) == 0;
    }

private:
    QLibrary library_;
    void* database_ = nullptr;
};
