#pragma once

#include "core/GitWorker.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <filesystem>

namespace {

QTemporaryDir temporaryGitDirectory() {
    std::error_code error;
    const auto path = std::filesystem::canonical(QDir::temp().filesystemPath(), error);
    return QTemporaryDir((error ? QDir::temp() : QDir(path)).filePath("jeditor-git-XXXXXX"));
}

struct TestRepo {
    QTemporaryDir dir = temporaryGitDirectory();

    je::GitContext context() const {
        return {QStringLiteral("git"), dir.path(), dir.filePath(".git"),
                QProcessEnvironment::systemEnvironment(), std::make_shared<std::atomic_bool>(false)};
    }

    QByteArray git(const QStringList& arguments) const {
        QProcess process;
        process.setWorkingDirectory(dir.path());
        process.start(QStringLiteral("git"), arguments);
        process.closeWriteChannel();
        if (!process.waitForFinished(10000) || process.exitCode() != 0)
            QTest::qFail(process.readAllStandardError().constData(), __FILE__, __LINE__);
        return process.readAllStandardOutput();
    }

    void write(const QString& path, const QByteArray& text) const {
        QFile file(dir.filePath(path));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(text), text.size());
    }

    void init() const {
        QVERIFY(dir.isValid());
        git({"init", "-b", "main"});
        git({"config", "user.email", "test@example.invalid"});
        git({"config", "user.name", "Unit Tests"});
        git({"config", "commit.gpgsign", "false"});
        git({"config", "core.autocrlf", "false"});
        write("example.txt", "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n");
        write("other.txt", "other\n");
        git({"add", "."});
        git({"commit", "-m", "initial"});
        write("example.txt", "ONE\nextra\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nTEN\n");
        write("other.txt", "changed\n");
    }
};

}  // namespace
