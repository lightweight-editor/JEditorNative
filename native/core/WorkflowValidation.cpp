#include "core/WorkflowData_p.h"

#include "core/AgentHandoff.h"
#include "core/HandoffPackage.h"
#include "core/SequencePackage.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace je {
namespace {

using Limits = WorkflowLimits;
using Mode = WorkflowCheck::Mode;

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowValidation", message);
}

QStringList dependencies(const WorkflowDefinition& plan, const QString& id, QSet<QString>& visited, QStringList& stack) {
    const auto loop = stack.indexOf(id);
    if (loop >= 0) return stack.mid(loop) << id;
    if (visited.contains(id)) return {};
    visited.insert(id);
    stack.append(id);
    for (const auto& need : plan.find(id)->needs) {
        const auto cycle = dependencies(plan, need, visited, stack);
        if (!cycle.isEmpty()) return cycle;
    }
    stack.removeLast();
    return {};
}

QStringList graphCycle(const WorkflowDefinition& plan) {
    QSet<QString> visited;
    QStringList stack;
    for (const auto& step : plan.steps) {
        const auto cycle = dependencies(plan, step.id, visited, stack);
        if (!cycle.isEmpty()) return cycle;
    }
    return {};
}

QString scopeFile(QString value) {
    if (value.startsWith(u'!')) value.remove(0, 1);
    if (value.endsWith(u'/')) value.chop(1);
    return value;
}

class Validator {
public:
    QString validate(const WorkflowDefinition& plan) {
        if (!identifier(plan.id, "id") || !text(plan.name, "name", Limits::kLabel)) return error_;
        if (plan.inputs.size() > Limits::kInputs) return tr("inputs · Use at most 16 inputs.");
        if (plan.steps.isEmpty() || plan.steps.size() > Limits::kSteps) return tr("steps · Define 1 to 64 steps.");
        for (qsizetype i = 0; i < plan.inputs.size(); ++i) {
            const auto prefix = QStringLiteral("inputs[%1].").arg(i);
            const auto& item = plan.inputs.at(i);
            if (!unique(item.id, prefix + "id", inputs_) || !text(item.label, prefix + "label", Limits::kLabel)) return error_;
        }
        QSet<QString> steps;
        for (qsizetype i = 0; i < plan.steps.size(); ++i) {
            if (!unique(plan.steps.at(i).id, QStringLiteral("steps[%1].id").arg(i), steps)) return error_;
        }
        for (qsizetype i = 0; i < plan.steps.size(); ++i) {
            const auto prefix = QStringLiteral("steps[%1].").arg(i);
            const auto& item = plan.steps.at(i);
            if (!text(item.goal, prefix + "goal", Limits::kText, true) || !needs(item.needs, prefix + "needs", steps)) return error_;
            if (const auto* work = item.handoff(); work && !handoff(*work, prefix)) return error_;
            if (const auto* test = item.check(); test && !check(*test, prefix)) return error_;
        }
        if (!missing_.isEmpty()) return tr("Undeclared inputs · %1").arg(missing_.join(", "));
        const auto cycle = graphCycle(plan);
        if (!cycle.isEmpty()) return tr("Dependency cycle · %1").arg(cycle.join(QStringLiteral(" → ")));
        return {};
    }

private:
    QSet<QString> inputs_;
    QStringList missing_;
    QString error_;

    bool fail(const QString& path, const QString& message) {
        error_ = path + QStringLiteral(" · ") + message;
        return false;
    }

    bool identifier(const QString& value, const QString& path) {
        if (workflow::validId(value)) return true;
        return fail(path, tr("Start with a lowercase letter. Use up to 48 lowercase letters, digits and hyphens."));
    }

    bool unique(const QString& value, const QString& path, QSet<QString>& ids) {
        if (!identifier(value, path)) return false;
        if (ids.contains(value)) return fail(path, tr("Duplicate ID · %1").arg(value));
        ids.insert(value);
        return true;
    }

    bool text(const QString& value, const QString& path, int limit, bool allowInputs = false) {
        if (value.size() > limit * 2 || !handoffFormat::safeText(value) || value.trimmed().isEmpty()
            || (value.size() > limit && value.toUcs4().size() > limit)) {
            return fail(path, tr("Enter one line of up to %1 characters without control codes.").arg(limit));
        }
        if (workflowSensitive(value)) return fail(path, tr("Remove possible credentials before continuing."));
        if (value.contains("{{") || value.contains("}}")) {
            if (!allowInputs || !references(value, path))
                return fail(path, tr("Use only {{input.id}} in goals and acceptance criteria."));
        }
        return true;
    }

    bool references(const QString& value, const QString& path) {
        static const QRegularExpression marker(QStringLiteral(R"((?<!\{)\{\{input\.([a-z][a-z0-9-]{0,47})\}\}(?!\}))"));
        auto matches = marker.globalMatch(value);
        QSet<QString> seen;
        while (matches.hasNext()) {
            const auto id = matches.next().captured(1);
            if (inputs_.contains(id) || seen.contains(id)) continue;
            missing_.append(id + " (" + path + ")");
            seen.insert(id);
        }
        const auto rest = QString(value).remove(marker);
        return !rest.contains("{{") && !rest.contains("}}");
    }

    bool needs(const QStringList& list, const QString& path, const QSet<QString>& steps) {
        if (list.size() > Limits::kNeeds) return fail(path, tr("Use at most 16 prerequisites per step."));
        QSet<QString> ids;
        for (qsizetype i = 0; i < list.size(); ++i) {
            const auto field = path + QStringLiteral("[%1]").arg(i);
            const auto& id = list.at(i);
            if (!unique(id, field, ids)) return false;
            if (!steps.contains(id)) return fail(field, tr("Missing prerequisite · %1").arg(id));
        }
        return true;
    }

    bool handoff(const WorkflowHandoff& work, const QString& prefix) {
        if (work.role != PartRole::Review && work.role != PartRole::Fix && work.role != PartRole::Test)
            return fail(prefix + "role", tr("Choose a fix, test or review role."));
        if (work.scope.isEmpty() || work.scope.size() > Limits::kScope)
            return fail(prefix + "scope", tr("Specify 1 to 32 relative paths."));
        if (work.criteria.isEmpty() || work.criteria.size() > Limits::kCriteria)
            return fail(prefix + "criteria", tr("Specify 1 to 32 acceptance criteria."));
        QSet<QString> paths, criteria;
        for (qsizetype i = 0; i < work.scope.size(); ++i) {
            const auto field = prefix + QStringLiteral("scope[%1]").arg(i);
            const auto& rule = work.scope.at(i);
            if (!text(rule, field, Limits::kText)) return false;
            if (paths.contains(rule) || !validScopePath(rule) || !handoffFormat::safePath(scopeFile(rule)))
                return fail(field, tr("Use a unique project-relative path without wildcards."));
            paths.insert(rule);
        }
        for (qsizetype i = 0; i < work.criteria.size(); ++i) {
            const auto field = prefix + QStringLiteral("criteria[%1].").arg(i);
            const auto& item = work.criteria.at(i);
            if (!unique(item.id, field + "id", criteria) || !text(item.text, field + "text", Limits::kText, true)) return false;
        }
        return true;
    }

    bool check(const WorkflowCheck& test, const QString& prefix) {
        const auto& order = test.order;
        if (!identifier(test.slot, prefix + "slot")) return false;
        if (test.mode != Mode::Ordered) {
            if ((test.mode != Mode::Full && test.mode != Mode::Local) || !order.nodes.isEmpty()
                || order.target != -1 || !order.required.isEmpty()) return fail(prefix + "mode", tr("Only ordered checks can specify a sequence."));
            return true;
        }
        if (order.nodes.isEmpty() || order.nodes.size() > SequencePlan::kLimit || !order.required.isEmpty())
            return fail(prefix + "order", tr("Include 1 to 50 pytest nodes in order."));
        if (order.target < 0 || order.target >= order.nodes.size())
            return fail(prefix + "target", tr("Choose a position from 1 to %1.").arg(order.nodes.size()));
        for (qsizetype i = 0; i < order.nodes.size(); ++i) {
            const auto field = prefix + QStringLiteral("order[%1]").arg(i);
            const auto& node = order.nodes.at(i);
            if (!text(node, field, Limits::kText)) return false;
            if (!shareableNode(node)) return fail(field, tr("Specify a project-relative pytest node with a test name."));
        }
        return true;
    }
};

bool local(const QDir& root, const QString& relative, bool folder, bool& missing) {
    if (!handoffFormat::inside(root, relative, missing)) return false;
    if (!missing) {
        const QFileInfo info(root.filePath(relative));
        return folder ? info.isDir() : info.isFile();
    }
    // 缺檔可表示預計新增，但最近存在的父項仍須是目錄。
    // A planned file can be absent, but its closest existing parent must be a directory.
    const auto parts = relative.split(u'/');
    auto path = root.path();
    for (const auto& part : parts) {
        path += u'/' + part;
        const QFileInfo info(path);
        if (!info.exists()) return true;
        if (!info.isDir()) return false;
    }
    return false;
}

}  // namespace

bool workflow::validId(const QString& value) {
    static const QRegularExpression id(QStringLiteral(R"(\A[a-z][a-z0-9-]{0,47}\z)"));
    return value.size() <= WorkflowLimits::kId && value.isValidUtf16() && value.contains(id) && !workflowSensitive(value);
}

QString workflow::definitionProblem(const WorkflowDefinition& plan) {
    return Validator().validate(plan);
}

QString workflow::projectProblem(const WorkflowDefinition& plan, const QString& project, QStringList& missing) {
    if (project.isEmpty()) return {};
    const QFileInfo info(project);
    const auto canonicalRoot = info.canonicalFilePath();
    if (!info.isDir() || canonicalRoot.isEmpty()) return tr("Select an existing project folder.");
    const QDir root(canonicalRoot);
    QSet<QString> visited;
    for (qsizetype i = 0; i < plan.steps.size(); ++i) {
        const auto& step = plan.steps.at(i);
        const auto* work = step.handoff();
        const auto* test = step.check();
        if (!work && !test) continue;
        const auto& rules = work ? work->scope : test->order.nodes;
        for (qsizetype j = 0; j < rules.size(); ++j) {
            const auto& rule = rules.at(j);
            const auto file = work ? scopeFile(rule) : rule.section("::", 0, 0);
            const bool folder = work && rule.endsWith(u'/');
            const auto key = folder ? file + u'/' : file;
            if (visited.contains(key)) continue;
            visited.insert(key);
            bool absent = false;
            if (!local(root, file, folder, absent)) {
                const auto field = QStringLiteral("steps[%1].%2[%3]").arg(i).arg(work ? "scope" : "order").arg(j);
                return tr("%1 · Check the path, file type and links within the project.").arg(field);
            }
            if (absent) missing.append(key);
        }
    }
    return {};
}

QString workflowProblem(const WorkflowDefinition& plan, const QString& project) {
    const auto problem = workflow::definitionProblem(plan);
    if (!problem.isEmpty()) return problem;
    if (workflow::canonical(plan).size() > Limits::kBytes) return tr("Split this workflow into definitions of at most 256 KiB.");
    QStringList missing;
    return workflow::projectProblem(plan, project, missing);
}

}  // namespace je
