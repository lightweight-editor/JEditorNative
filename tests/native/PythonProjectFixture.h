#pragma once

#include "syntax/PythonProjectIndex.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class PythonProjectFixture {
public:
    PythonProjectFixture() { request.layout = je::ProjectLayout(dir.path()); }

    void file(const QString& name, const QString& text, bool unsaved = false) {
        const QString path = dir.filePath(name);
        if (unsaved) {
            request.buffers.insert(path, text);
            return;
        }
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto bytes = text.toUtf8();
        QCOMPARE(file.write(bytes), bytes.size());
        request.files.append(name);
    }

    je::PythonProject index() const { return je::indexPythonProject(request, cancel); }

    QTemporaryDir dir;
    je::PythonSourceRequest request;
    std::atomic_bool cancel = false;
};
