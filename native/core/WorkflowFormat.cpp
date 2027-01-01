#include "core/WorkflowData_p.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {
namespace {

using workflow::Value;
using Mode = WorkflowCheck::Mode;
using Limits = WorkflowLimits;
constexpr auto kFormat = "jeditor-workflow/1";

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowFormat", message);
}

class DefinitionReader {
public:
    WorkflowRead read(const Value& root, const QString& project) {
        if (root.at("format").type != Value::String || root.at("format").text != kFormat)
            return {{}, tr("Unsupported format. Use jeditor-workflow/1.")};
        if (!fields(root, {}, {"format", "id", "name", "inputs", "steps"})) return {{}, error_};
        WorkflowDefinition plan;
        plan.id = text(root, "id", {});
        plan.name = text(root, "name", {});
        const auto& inputs = root.at("inputs");
        if (inputs.type != Value::Absent && list(inputs, "inputs", Limits::kInputs)) {
            for (const auto& input : inputs.items) {
                const auto path = QStringLiteral("inputs[%1].").arg(plan.inputs.size());
                if (!fields(input, path, {"id", "label"})) return {{}, error_};
                plan.inputs.append({text(input, "id", path), text(input, "label", path)});
            }
        }
        const auto& steps = root.at("steps");
        if (list(steps, "steps", Limits::kSteps)) {
            for (const auto& step : steps.items) {
                const auto path = QStringLiteral("steps[%1].").arg(plan.steps.size());
                plan.steps.append(readStep(step, path));
                if (!error_.isEmpty()) return {{}, error_};
            }
        }
        if (error_.isEmpty()) error_ = workflowProblem(plan, project);
        if (!error_.isEmpty()) return {{}, error_};
        return {std::move(plan), {}};
    }

private:
    QString error_;

    bool fail(const QString& path, const Value& field) {
        if (error_.isEmpty()) {
            error_ = field.type == Value::Absent ? tr("Missing field · %1").arg(path)
                                                  : tr("Line %1 · Invalid workflow field · %2").arg(field.line).arg(path);
        }
        return false;
    }

    bool fields(const Value& object, const QString& path, const QStringList& allowed) {
        if (object.type != Value::Object) return fail(path.chopped(1), object);
        for (const auto& item : object.items) {
            if (!allowed.contains(item.key)) {
                const auto key = workflow::validId(item.key) ? item.key : QStringLiteral("…");
                return fail(path + key, item);
            }
        }
        return true;
    }

    QString text(const Value& object, const QString& key, const QString& path) {
        const auto& field = object.at(key);
        if (field.type != Value::String) fail(path + key, field);
        return field.text;
    }

    bool list(const Value& field, const QString& path, int limit) {
        if (field.type != Value::Array) return fail(path, field);
        if (field.items.size() > limit && error_.isEmpty()) error_ = tr("%1 · Split into groups of at most %2.").arg(path).arg(limit);
        return error_.isEmpty();
    }

    QStringList strings(const Value& field, const QString& path, int limit) {
        QStringList values;
        if (list(field, path, limit)) {
            for (const auto& value : field.items) {
                if (value.type != Value::String) {
                    fail(path + QStringLiteral("[%1]").arg(values.size()), value);
                    break;
                }
                values.append(value.text);
            }
        }
        return values;
    }

    WorkflowHandoff readHandoff(const Value& step, const QString& path) {
        WorkflowHandoff handoff;
        const auto role = text(step, "role", path);
        if (role == "review") handoff.role = PartRole::Review;
        else if (role == "test") handoff.role = PartRole::Test;
        else if (role != "fix") fail(path + "role", step.at("role"));
        handoff.scope = strings(step.at("scope"), path + "scope", Limits::kScope);
        const auto& rules = step.at("criteria");
        if (list(rules, path + "criteria", Limits::kCriteria)) {
            for (const auto& rule : rules.items) {
                const auto prefix = path + QStringLiteral("criteria[%1].").arg(handoff.criteria.size());
                if (!fields(rule, prefix, {"id", "text"})) break;
                handoff.criteria.append({text(rule, "id", prefix), text(rule, "text", prefix)});
            }
        }
        return handoff;
    }

    WorkflowCheck readCheck(const Value& step, const QString& path) {
        WorkflowCheck check;
        check.slot = text(step, "slot", path);
        const auto mode = text(step, "mode", path);
        if (mode == "ordered") {
            check.mode = Mode::Ordered;
            check.order.nodes = strings(step.at("order"), path + "order", SequencePlan::kLimit);
            const auto& target = step.at("target");
            bool ok = false;
            const auto number = target.text.toInt(&ok);
            if (target.type != Value::Number || !ok || number < 1 || number > SequencePlan::kLimit) fail(path + "target", target);
            else check.order.target = number - 1;
        } else if (mode == "full") check.mode = Mode::Full;
        else if (mode != "local") fail(path + "mode", step.at("mode"));
        return check;
    }

    WorkflowStep readStep(const Value& step, const QString& path) {
        WorkflowStep result;
        result.id = text(step, "id", path);
        result.goal = text(step, "goal", path);
        const auto& needs = step.at("needs");
        if (needs.type != Value::Absent) result.needs = strings(needs, path + "needs", Limits::kNeeds);
        const auto kind = text(step, "kind", path);
        QStringList allowed{"id", "kind", "goal", "needs"};
        if (kind == "handoff") {
            allowed << "role" << "scope" << "criteria";
            result.task = readHandoff(step, path);
        } else if (kind == "check") {
            allowed << "slot" << "mode";
            if (step.at("mode").text == "ordered") allowed << "target" << "order";
            result.task = readCheck(step, path);
        } else if (kind != "manual") fail(path + "kind", step.at("kind"));
        fields(step, path, allowed);
        return result;
    }
};

QJsonObject stepJson(const WorkflowStep& step) {
    auto needs = step.needs;
    needs.sort();
    QJsonObject out{{"id", step.id}, {"goal", step.goal}, {"needs", QJsonArray::fromStringList(needs)}};
    if (const auto* handoff = step.handoff()) {
        out.insert("kind", "handoff");
        out.insert("role", handoff->role == PartRole::Fix ? "fix" : handoff->role == PartRole::Review ? "review" : "test");
        out.insert("scope", QJsonArray::fromStringList(handoff->scope));
        QJsonArray criteria;
        for (const auto& item : handoff->criteria) criteria.append(QJsonObject{{"id", item.id}, {"text", item.text}});
        out.insert("criteria", criteria);
    } else if (const auto* check = step.check()) {
        out.insert("kind", "check");
        out.insert("slot", check->slot);
        out.insert("mode", check->mode == Mode::Local ? "local" : check->mode == Mode::Full ? "full" : "ordered");
        if (check->mode == Mode::Ordered) {
            out.insert("order", QJsonArray::fromStringList(check->order.nodes));
            out.insert("target", check->order.target + 1);
        }
    } else out.insert("kind", "manual");
    return out;
}

}  // namespace

WorkflowRead workflow::readDefinition(const Value& root, const QString& project) {
    return DefinitionReader().read(root, project);
}

WorkflowRead decodeWorkflow(const QByteArray& bytes, const QString& project) {
    const auto document = workflow::readData(bytes);
    if (!document.error.isEmpty()) return {{}, document.error};
    return workflow::readDefinition(document.root, project);
}

QByteArray workflow::canonical(const WorkflowDefinition& plan) {
    QJsonArray inputs, steps;
    for (const auto& input : plan.inputs) inputs.append(QJsonObject{{"id", input.id}, {"label", input.label}});
    for (const auto& step : plan.steps) steps.append(stepJson(step));
    const QJsonObject object{{"format", kFormat}, {"id", plan.id}, {"name", plan.name}, {"inputs", inputs}, {"steps", steps}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray encodeWorkflow(const WorkflowDefinition& plan) {
    if (!workflow::definitionProblem(plan).isEmpty()) return {};
    const auto bytes = workflow::canonical(plan);
    return bytes.size() > Limits::kBytes ? QByteArray{} : bytes;
}

QByteArray workflowDigest(const WorkflowDefinition& plan) {
    const auto bytes = encodeWorkflow(plan);
    return bytes.isEmpty() ? QByteArray{} : QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

}  // namespace je
