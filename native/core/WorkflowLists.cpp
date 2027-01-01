#include "core/WorkflowSources_p.h"

#include "core/HandoffPackage.h"
#include "core/WorkflowData_p.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace je::workflow {
namespace {

using Row = WorkflowCandidate;
using Type = WorkflowSourceKind;

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowLists", message);
}

bool cleanTree(const Value& value) {
    if (value.key == "$ref" || value.key == "<<") return false;
    if (workflowSensitive(value.key) || workflowSensitive(value.text)) return false;
    for (const auto& child : value.items) {
        if (!cleanTree(child)) return false;
    }
    return true;
}

QString fieldName(const QString& key, qsizetype index) {
    if (!key.isEmpty() && key.size() <= WorkflowLimits::kLabel && handoffFormat::safeText(key)) return key;
    return QStringLiteral("#%1").arg(index + 1);
}

QString childPath(const QString& path, const Value& child, qsizetype index, bool array) {
    if (array) return path + QStringLiteral("[%1]").arg(index);
    return (path.isEmpty() ? QString{} : path + u'.') + fieldName(child.key, index);
}

void skipped(WorkflowSource& input, const Value& value, const QString& path, const QString& reason) {
    input.rows.append({Row::Decision, value.line, path, {}, {}, reason});
}

bool opaque(const QString& key) {
    static const QStringList commands{"run", "uses", "command", "commands", "script", "shell", "arguments", "args",
                                      "permissions", "env", "secrets", "token", "if", "matrix", "strategy", "artifacts"};
    return commands.contains(key, Qt::CaseInsensitive);
}

void listRows(WorkflowSource& input, const Value& parent, const QString& path, const QString& group, bool inList = false) {
    const bool array = parent.type == Value::Array;
    for (qsizetype i = 0; i < parent.items.size(); ++i) {
        const auto& item = parent.items.at(i);
        const auto field = childPath(path, item, i, array);
        const auto category = array ? group + "[]" : childPath(group, item, i, false);
        if (opaque(item.key)) {
            skipped(input, item, field, tr("Commands and conditions need a local decision."));
        } else if (item.type == Value::Object || item.type == Value::Array) {
            listRows(input, item, field, category, array);
        } else if ((array || inList) && item.type == Value::String) {
            input.rows.append({Row::Manual, item.line, field, category, item.text});
        } else {
            skipped(input, item, field, tr("Select a list and a text field, or rewrite this item."));
        }
    }
}

bool jobName(const QString& name) {
    static const QRegularExpression id(QStringLiteral(R"(\A[a-zA-Z_][a-zA-Z_0-9-]*\z)"));
    return name.size() <= WorkflowLimits::kLabel && name.contains(id);
}

QStringList staticNeeds(WorkflowSource& input, const Value& field, const QString& path) {
    QStringList ids;
    QSet<QString> seen;
    if (field.type == Value::Absent) return ids;
    const auto add = [&](const Value& item, const QString& location) {
        if (item.type != Value::String || !jobName(item.text) || seen.contains(item.text)) {
            skipped(input, item, location, tr("This prerequisite is dynamic, repeated or unsupported. Choose the dependency yourself."));
        } else {
            ids.append(item.text);
            seen.insert(item.text);
        }
    };
    if (field.type == Value::Array) {
        for (qsizetype i = 0; i < field.items.size(); ++i) add(field.items.at(i), path + QStringLiteral("[%1]").arg(i));
    } else add(field, path);
    return ids;
}

void ciConditions(WorkflowSource& input, const Value& object, const QString& path, const QStringList& known) {
    for (qsizetype i = 0; i < object.items.size(); ++i) {
        const auto& child = object.items.at(i);
        if (known.contains(child.key)) continue;
        const auto field = childPath(path, child, i, false);
        const auto reason = child.key == "strategy" ? tr("CI strategies and matrices are not evaluated.")
                                                    : tr("CI setting omitted. Verify the local equivalent.");
        skipped(input, child, field, reason);
    }
}

void jobRows(WorkflowSource& input, const Value& job, const QString& path) {
    if (!jobName(job.key) || job.type != Value::Object) {
        skipped(input, job, path, tr("Only static job IDs are supported."));
        return;
    }
    ciConditions(input, job, path, {"steps", "needs"});
    const auto upstream = staticNeeds(input, job.at("needs"), path + ".needs");
    const auto& steps = job.at("steps");
    if (steps.type != Value::Array || steps.items.isEmpty()) {
        skipped(input, job, path, tr("Choose a local substitute for this job."));
        return;
    }
    for (qsizetype i = 0; i < steps.items.size(); ++i) {
        const auto& item = steps.items.at(i);
        const auto location = path + QStringLiteral(".steps[%1]").arg(i);
        const auto& label = item.at("name");
        if (label.type != Value::String || label.text.contains("{{") || label.text.trimmed().isEmpty()) {
            skipped(input, item, location, tr("No static step name. Supply the purpose yourself."));
        } else {
            input.rows.append({Row::CiStep, label.line, location + ".name", path, label.text,
                               tr("Bind a local check. CI results and step order are not carried over."), job.key, upstream});
        }
        ciConditions(input, item, location, {"name"});
    }
}

void ciRows(WorkflowSource& input, const Value& root) {
    input.kind = Type::Ci;
    ciConditions(input, root, {}, {"jobs"});
    const auto& jobs = root.at("jobs");
    for (qsizetype i = 0; i < jobs.items.size(); ++i) {
        const auto& job = jobs.items.at(i);
        jobRows(input, job, "jobs." + fieldName(job.key, i));
    }
}

void definitionRows(WorkflowSource& input, const Value& root, const QString& project) {
    auto definition = readDefinition(root, project);
    input.error = definition.error;
    if (!definition.plan) return;
    input.plan = std::move(definition.plan);
    const auto& steps = root.at("steps");
    for (int i = 0; i < input.plan->steps.size(); ++i) {
        const auto& step = input.plan->steps.at(i);
        const auto path = QStringLiteral("steps[%1]").arg(i);
        input.rows.append({Row::Definition, steps.items.at(i).at("goal").line, path, input.plan->name, step.goal, {}, {}, {}, i});
    }
}

}  // namespace

void structuredRows(WorkflowSource& input, const QByteArray& bytes, const QString& project) {
    const auto syntax = input.kind == Type::Json ? Syntax::Json : input.kind == Type::Yaml ? Syntax::Yaml : Syntax::Auto;
    const auto document = readData(bytes, syntax);
    const auto& root = document.root;
    if (!document.error.isEmpty()) input.error = document.error;
    else if (!cleanTree(root)) input.error = tr("Remove external references, merge keys or possible credentials.");
    else if (root.has("format")) definitionRows(input, root, project);
    else if (root.at("jobs").type == Value::Object) ciRows(input, root);
    else if (root.type == Value::Object || root.type == Value::Array) {
        listRows(input, root, {}, {});
        if (input.kind == Type::Ci) skipped(input, root, "jobs", tr("Unknown CI format. Only selected text can be used."));
    } else input.error = tr("Select a workflow, a list or an object containing a list.");
}

}  // namespace je::workflow
