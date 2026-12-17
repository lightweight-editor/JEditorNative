#pragma once

#include "core/ProjectLayout.h"
#include "core/RunConfig.h"

#include <functional>

class QObject;

namespace je {

class FileIndex;

struct RunPreparation {
    RunConfig config;
    ProjectLayout layout;
    QStringList discovered;
    std::function<QString(QProcessEnvironment&)> setupPlots;
};

struct PreparedRun {
    RunCommand command;
    QString plotFolder;
    QString error;
    bool needsPython = false;
};

QString resolveProjectPython(const QString& root, const QStringList& discovered);
QObject* discoverRunConfigs(QObject* owner, FileIndex* index, const QString& root, std::function<void(RunImport)> ready);
void prepareRun(QObject* owner, FileIndex* index, RunPreparation request, std::function<void(PreparedRun)> ready);

}  // namespace je
