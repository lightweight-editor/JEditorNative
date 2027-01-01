#pragma once

#include "core/WorkflowFormat.h"

namespace je::workflow {

enum class Syntax { Auto, Json, Yaml };

// 在檢查重複鍵之前不能轉成 QJsonObject。保留順序，讓預覽能對回來源。
// Preserve order and positions for preview. A QJsonObject would silently collapse duplicate keys.
struct Value {
    enum Type { Absent, Object, Array, String, Number, Other };
    Type type = Absent;
    QString key;
    int line = 1;
    QString text;
    QList<Value> items;

    const Value& at(const QString& name) const;
    bool has(const QString& name) const { return at(name).type != Absent; }
};

struct Document {
    Value root;
    QString error;
};

QString sourceProblem(const QByteArray& bytes);
Syntax dataSyntax(QStringView trimmed);
Document readData(const QByteArray& bytes, Syntax syntax = Syntax::Auto);
WorkflowRead readDefinition(const Value& root, const QString& project);
bool validId(const QString& value);
QString definitionProblem(const WorkflowDefinition& plan);
QString projectProblem(const WorkflowDefinition& plan, const QString& project, QStringList& missing);
QByteArray canonical(const WorkflowDefinition& plan);

}  // namespace je::workflow
