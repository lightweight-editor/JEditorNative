#pragma once

#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QStringList>

#include <atomic>

namespace je {

struct RunCommand;

struct TestConditions {
    QString testDigest;
    QString configDigest;
    QString fixtureDigest;
    QStringList fixtures;
    QMap<int, QString> lines;
    QString pythonVersion;
};

enum class Comparison { Same, Changed, Unknown };
Comparison compareRuns(const TestConditions& before, const TestConditions& after);
QHash<QString, TestConditions> readTestConditions(const QString& report, const RunCommand& command,
                                                 const QDateTime& began, const std::atomic_bool& cancel);

}  // namespace je
