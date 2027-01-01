#include "core/WorkflowAssignments.h"

#include "core/WorkflowRun.h"
#include "core/WorkflowSensitive.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <algorithm>

namespace je {

namespace {

using Kind = HandoffItem::Kind;

QString tr(const char* text) {
    return QCoreApplication::translate("WorkflowAssignments", text);
}

bool substitute(QString& text, const QMap<QString, QString>& inputs) {
    static const QRegularExpression field(QStringLiteral(R"(\{\{input\.([a-z][a-z0-9-]{0,47})\}\})"));
    constexpr int kMaxText = 1024;
    QString result;
    qsizetype start = 0;
    auto matches = field.globalMatch(text);
    while (matches.hasNext()) {
        auto match = matches.next();
        const auto value = inputs.value(match.captured(1));
        if (value.trimmed().isEmpty()) return false;
        result += QStringView(text).sliced(start, match.capturedStart() - start);
        result += value;
        start = match.capturedEnd();
        if (result.size() > kMaxText * 2) return false;
    }
    result += QStringView(text).sliced(start);
    if (result.trimmed().isEmpty() || result.toUcs4().size() > kMaxText || !handoffFormat::safeText(result) ||
        workflowSensitive(result)) return false;
    text = std::move(result);
    return true;
}

bool allowContext(const HandoffDraft& context) {
    if (context.source || context.purpose != HandoffPurpose::Work) return false;
    for (const auto& item : context.items) {
        if (item.included && (item.kind == Kind::DebugStop || item.kind == Kind::Verification ||
                             item.kind == Kind::Coordination || item.sequenceSession)) return false;
    }
    return true;
}

bool appendTasks(WorkflowStage& stage, const WorkflowDefinition& plan, const QStringList& ids,
                 const HandoffDraft& context, const QString& recipient) {
    HandoffDraft seed;
    seed.goal = plan.name;
    seed.session = context.session;
    if (!context.empty() && (!ids.contains(recipient) || !allowContext(context))) return false;
    for (const auto& id : ids) {
        const auto* step = plan.find(id);
        if (!step || !step->handoff() || stage.assignments.rows.contains(id)) return false;
        auto& rows = stage.assignments.rows[id];
        for (const auto& item : step->handoff()->criteria) {
            rows.insert(static_cast<int>(seed.items.size()));
            seed.items.append({Kind::Criterion, tr("Acceptance criterion"), item.text});
        }
        if (id == recipient) {
            for (const auto& item : context.items) {
                if (!item.included || item.kind == Kind::Scope) continue;
                const auto& criteria = step->handoff()->criteria;
                if (item.kind == Kind::Criterion && !item.commentId && item.nodeId.isEmpty() &&
                    std::any_of(criteria.cbegin(), criteria.cend(), [&](const auto& c) { return c.text == item.body; })) continue;
                rows.insert(static_cast<int>(seed.items.size()));
                seed.items.append(item);
            }
        }
    }
    return stage.team.begin(seed);
}

bool addParts(WorkflowStage& stage, const WorkflowDefinition& plan, const QStringList& ids) {
    auto& team = stage.team;
    for (const auto& id : ids) {
        const auto& work = *plan.find(id);
        const auto& task = *work.handoff();
        if (!team.add(id, task.role)) return false;
        const auto index = static_cast<int>(team.parts.size()) - 1;
        team.parts[index].goal = work.goal;
        stage.assignments.primary.insert(id, index);
        stage.assignments.scope.insert(id, task.scope);
        stage.assignments.roles.insert(id, task.role);
        for (int row : stage.assignments.rows.value(id)) {
            if (!team.assign(index, row, true)) return false;
        }
        for (const auto& rule : task.scope) {
            if (team.addScope(index, rule) < 0) return false;
        }
    }
    for (const auto& id : ids) {
        for (const auto& dependency : plan.find(id)->needs) {
            if (ids.contains(dependency) &&
                !team.waitFor(stage.assignments.primary.value(id), stage.assignments.primary.value(dependency), true)) return false;
        }
    }
    return true;
}

QString addTestNodes(HandoffPackage& package, const SequencePlan& order) {
    QMap<QString, QString> keys;
    for (const auto& node : order.nodes) {
        if (keys.contains(node)) continue;
        const auto id = QStringLiteral("test_%1").arg(keys.size() + 1);
        keys.insert(node, id);
        package.items.append({.id = id, .kind = PackageItem::Test, .node = node});
    }
    return keys.value(order.nodes.at(order.target));
}

}  // namespace

std::optional<WorkflowDefinition> expandWorkflow(WorkflowDefinition plan, const QMap<QString, QString>& inputs) {
    if (inputs.size() != plan.inputs.size()) return {};
    for (const auto& field : std::as_const(plan.inputs)) {
        const auto value = inputs.value(field.id);
        if (value.trimmed().isEmpty() || !handoffFormat::safeText(value) || value.toUcs4().size() > 1024 ||
            workflowSensitive(value)) return {};
    }
    for (auto& step : plan.steps) {
        if (!substitute(step.goal, inputs)) return {};
        if (auto* work = std::get_if<WorkflowHandoff>(&step.task)) {
            for (auto& criterion : work->criteria) {
                if (!substitute(criterion.text, inputs)) return {};
            }
        }
    }
    return plan;
}

WorkflowStage prepareWorkflowStage(const WorkflowDefinition& plan, const QStringList& ids, HandoffTeam current,
                                   const HandoffDraft& context, const QString& recipient) {
    WorkflowStage stage;
    if (!current.source.empty() || !current.parts.isEmpty()) {
        stage.error = tr("Finish the current work plan first. Its receipts will not be replaced.");
    } else if (ids.isEmpty() || ids.size() > HandoffTeam::kLimit) {
        stage.error = tr("Choose between one and %1 assignments for this stage.").arg(HandoffTeam::kLimit);
    } else {
        stage.team = std::move(current);
        if (!appendTasks(stage, plan, ids, context, recipient) || !addParts(stage, plan, ids)) {
            stage = {};
            stage.error = tr("Cannot combine these assignments. Check the draft, dependencies and scope limits.");
        } else if (!context.empty()) {
            auto& part = stage.team.parts[stage.assignments.primary.value(recipient)];
            if (!context.goal.isEmpty() && context.goal != part.goal) part.goal += QStringLiteral("\n\n") + context.goal;
            for (const auto& item : context.items) {
                if (item.included && item.kind == Kind::Scope &&
                    stage.team.addScope(stage.assignments.primary.value(recipient), item.body) < 0) {
                    stage.error = tr("Cannot include the selected scope. Check for invalid paths or too many rules.");
                    break;
                }
            }
        }
    }
    if (stage.error.isEmpty()) {
        for (const auto& id : ids) {
            const int index = stage.assignments.primary.value(id);
            stage.assignments.goals.insert(id, stage.team.parts.at(index).goal);
        }
    }
    return stage;
}

WorkflowDefinition workflowDraftTemplate(const HandoffDraft& draft, const QMap<int, QString>& commentPaths) {
    if (draft.empty()) return {};
    WorkflowDefinition plan{.id = "new-workflow", .name = tr("My workflow")};
    WorkflowHandoff task;
    task.scope = draft.scope();
    if (task.scope.isEmpty()) {
        task.role = PartRole::Review;
        for (const auto& item : draft.items) {
            if (!item.included) continue;
            QString path;
            if (item.kind == Kind::Comment) path = commentPaths.value(item.commentId);
            if (item.kind == Kind::Path && !item.external) path = item.body;
            if (item.kind == Kind::Failure && item.nodeId.contains("::")) path = item.nodeId.section("::", 0, 0);
            if (!path.startsWith('!') && validScopePath(path) && handoffFormat::safePath(path) && !workflowSensitive(path)
                && !task.scope.contains(path)) task.scope << path;
        }
    }
    for (const auto& item : draft.criteria())
        task.criteria.append({QStringLiteral("criterion-%1").arg(task.criteria.size() + 1), item.text});
    if (task.criteria.isEmpty())
        task.criteria.append({"findings", tr("Describe the finding and cite the relevant file or test.")});
    auto goal = draft.goal;
    if (goal.trimmed().isEmpty()) goal = draft.includes(Kind::Failure) ? tr("Investigate the selected test failures.")
                                                                      : tr("Review the selected changes.");
    plan.steps.append({.id = "handoff", .goal = goal, .task = task});
    if (draft.includes(Kind::Failure)) {
        plan.steps.append({.id = "verify", .goal = tr("Rerun the full test configuration."), .needs = {"handoff"},
                           .task = WorkflowCheck{.slot = "tests", .mode = WorkflowCheck::Mode::Full}});
    }
    return plan;
}

bool workflowAllowsEdit(const QStringList& rules, const QString& path) {
    bool allowed = false;
    for (const auto& rule : rules) {
        const bool protect = rule.startsWith(u'!');
        const auto relative = QStringView(rule).sliced(protect ? 1 : 0);
        if (relative != path && !(relative.endsWith(u'/') && path.startsWith(relative))) continue;
        if (protect) return false;
        allowed = true;
    }
    return allowed;
}

QString WorkflowAssignments::owner(const HandoffTeam& team, int part) const {
    if (part < 0 || part >= team.parts.size()) return {};
    const auto& value = team.parts.at(part);
    QString id;
    for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
        if (!value.rows.intersects(it.value())) continue;
        if (!id.isEmpty()) return {};
        id = it.key();
    }
    return id;
}

QStringList WorkflowAssignments::issues(const HandoffTeam& team, const QString& step) const {
    QStringList gaps;
    if (!rows.contains(step) || rows.value(step).isEmpty()) return {tr("Prepare this assignment in a new stage.")};
    QSet<int> parts;
    for (int row : rows.value(step)) {
        auto owners = team.owners(row);
        if (owners.isEmpty()) gaps << tr("An original item has no owner.");
        for (int ownerIndex : owners) {
            parts.insert(ownerIndex);
            if (!team.selected.contains(ownerIndex) || owner(team, ownerIndex) != step)
                gaps << tr("Check the owners of the original items in the work plan.");
        }
    }
    for (int index : parts) {
        const auto& part = team.parts.at(index);
        if (part.agentRole() != roles.value(step) || part.goal != goals.value(step))
            gaps << tr("Restore the original role and goal, or save a new workflow version.");
        const auto assigned = team.scopeRules(index);
        const auto rules = scope.value(step);
        for (const auto& path : assigned) {
            if (!path.startsWith(u'!') && !rules.contains(path) && !workflowAllowsEdit(rules, path))
                gaps << tr("The path %1 is outside this assignment. Edit the workflow to add it.").arg(path);
        }
        for (const auto& path : rules) {
            if (!assigned.contains(path)) gaps << tr("Restore the original scope rule: %1").arg(path);
        }
    }
    for (const auto& conflict : reviewAssignments(team)) {
        if (!parts.contains(conflict.left) && !parts.contains(conflict.right)) continue;
        if (conflict.kind == ScopeOverlap::BothProtected || conflict.kind == ScopeOverlap::ReviewOnly) continue;
        if (std::none_of(team.agreements.cbegin(), team.agreements.cend(), [&](const auto& entry) {
                return entry.issue == conflict;
            })) gaps << tr("Resolve the scope conflict in the work plan: %1").arg(conflict.path);
    }
    gaps.removeDuplicates();
    return gaps;
}

QStringList workflowSequenceSteps(const WorkflowDefinition& plan, const QString& owner) {
    QSet<QString> reachable{owner};
    QStringList result;
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& step : plan.steps) {
            if (reachable.contains(step.id)) continue;
            if (std::any_of(step.needs.cbegin(), step.needs.cend(), [&](const auto& id) { return reachable.contains(id); })) {
                reachable.insert(step.id);
                grew = true;
            }
        }
    }
    for (const auto& step : plan.steps) {
        if (reachable.contains(step.id) && step.check() && step.check()->mode == WorkflowCheck::Mode::Ordered)
            result.append(step.id);
    }
    return result;
}

WorkflowPacket workflowPacket(const WorkflowStep& step, const QString& tree, const SequencePlan* order) {
    WorkflowPacket packet;
    auto& package = packet.package;
    const auto* work = step.handoff();
    if (!work || work->criteria.isEmpty() || tree.isEmpty() || (order && !order->valid())) {
        packet.error = tr("Choose a handoff and check the saved version and test order.");
        return packet;
    }
    package.id = QStringLiteral("workflow-") + workflowId();
    package.version = 2;
    package.tree = tree;
    package.items.append({.id = "step_goal", .kind = PackageItem::Criterion, .text = step.goal});
    const auto role = work->role == PartRole::Review ? tr("Review independently. Do not edit files.")
                      : work->role == PartRole::Test ? tr("Add or update tests within the agreed scope.")
                                                     : tr("Fix the implementation within the agreed scope.");
    package.items.append({.id = "step_role", .kind = PackageItem::Criterion, .text = role});
    for (const auto& scope : work->scope) {
        const auto id = QStringLiteral("scope_%1").arg(package.items.size());
        package.items.append({.id = id, .kind = PackageItem::Scope, .path = scope});
    }
    const auto target = order ? addTestNodes(package, *order) : QString();
    for (const auto& item : work->criteria) {
        package.items.append({.id = item.id, .kind = PackageItem::Criterion, .text = item.text,
                              .link = item.id == work->criteria.first().id ? target : QString()});
    }
    packet.error = decodePackage(encodePackage(package)).error;
    if (order && packet.error.isEmpty()) {
        SequencePackage sequence{workflowId(), reference(package), work->criteria.first().id,
                                 {order->single(), *order, order->targetFirst()}};
        const auto parsed = decodeSequence(encodeSequence(sequence));
        if (!parsed.package) packet.error = parsed.error;
        else packet.sequence = std::move(sequence);
    }
    return packet;
}

HandoffDraft workflowPacketDraft(const HandoffPackage& package) {
    HandoffDraft draft;
    for (const auto& item : package.items) {
        if (item.kind == PackageItem::Scope) {
            const auto label = item.path.startsWith(u'!') ? tr("Do not modify") : tr("In scope");
            draft.items.append({Kind::Scope, label, item.path});
        } else if (item.kind == PackageItem::Criterion && item.id == "step_goal") {
            draft.goal = item.text;
        } else if (item.kind == PackageItem::Criterion && item.id == "step_role") {
            draft.items.append({Kind::Coordination, tr("Requested role"), item.text});
        } else if (item.kind == PackageItem::Criterion) {
            draft.items.append({Kind::Criterion, tr("Acceptance criterion"), item.text});
        } else if (item.kind == PackageItem::Test) {
            draft.items.append({.kind = Kind::Path, .title = tr("Requested test"), .body = item.node, .external = true});
        }
    }
    return draft;
}

}  // namespace je
