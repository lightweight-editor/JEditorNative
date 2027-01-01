#include "core/WorkflowSources_p.h"

#include "core/HandoffPackage.h"
#include "core/WorkflowData_p.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <utility>

namespace je {
namespace {

using Choice = WorkflowChoice;
using Row = WorkflowCandidate;
using Limits = WorkflowLimits;

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowImport", message);
}

QString prefixed(const QString& prefix, const QString& id) {
    return prefix.isEmpty() ? id : prefix + u'-' + id;
}

void prefixBindings(WorkflowStep& step, const QString& prefix) {
    if (prefix.isEmpty()) return;
    const auto key = "{{input." + prefix + u'-';
    step.goal.replace("{{input.", key);
    if (auto* work = std::get_if<WorkflowHandoff>(&step.task)) {
        for (auto& item : work->criteria) item.text.replace("{{input.", key);
    }
    if (auto* check = std::get_if<WorkflowCheck>(&step.task)) check->slot = prefixed(prefix, check->slot);
}

bool usesInput(const WorkflowStep& step, const QString& id) {
    const auto marker = "{{input." + id + "}}";
    if (step.goal.contains(marker)) return true;
    if (const auto* work = step.handoff()) {
        for (const auto& item : work->criteria) {
            if (item.text.contains(marker)) return true;
        }
    }
    return false;
}

class Composition {
public:
    Composition(const QList<WorkflowSource>& sources, const WorkflowSelections& choices) : sources_(sources), picks_(choices) {}

    WorkflowDraft merge(const WorkflowDefinition& initial) {
        out_.plan = initial;
        out_.error = workflowSourceProblem(sources_);
        if (!out_.error.isEmpty()) return out_;
        for (const auto& step : initial.steps) taken_.insert(step.id);
        for (const auto& input : initial.inputs) inputs_.insert(input.id);
        for (const auto& source : sources_) {
            auto& note = out_.notes.sources.emplaceBack();
            note.digest = source.digest;
            note.origin = source.path;
            note.bytes = source.bytes;
            note.excluded = static_cast<int>(source.rows.size());
        }
        if (picks_.choices.isEmpty()) fail(tr("Select the items to include."));
        for (const auto& choice : orderedChoices()) {
            if (!prepare(choice)) return out_;
        }
        for (int index = 0; index < sources_.size(); ++index) {
            if (!addInputs(index)) return out_;
        }
        for (const auto& link : links_) {
            if (!connect(link)) return out_;
        }
        for (const auto& choice : additions_) {
            if (!attach(choice)) return out_;
        }
        exclusions();
        return out_;
    }

private:
    struct Link {
        int index;
        int source;
        int row;
    };
    const QList<WorkflowSource>& sources_;
    const WorkflowSelections& picks_;
    WorkflowDraft out_;
    QSet<QString> taken_, inputs_, instructions_;
    QMap<int, QSet<int>> chosen_;
    QMap<int, QMap<QString, QString>> names_;
    QMap<int, QMap<QString, QStringList>> jobs_;
    QMap<int, QString> previous_;
    QList<Choice> additions_;
    QList<Link> links_;

    // 可攜定義保留陣列順序。一般清單則依勾選順序串接。
    // Preserve array order within each portable document and selection order for ordinary lists.
    QList<Choice> orderedChoices() const {
        auto result = picks_.choices;
        for (int i = 0; i < sources_.size(); ++i) {
            if (!sources_.at(i).plan) continue;
            QList<Choice> steps;
            for (const auto& choice : picks_.choices) {
                if (choice.source == i) steps.append(choice);
            }
            std::sort(steps.begin(), steps.end(), [](const Choice& a, const Choice& b) { return a.row < b.row; });
            auto next = steps.cbegin();
            for (auto& choice : result) {
                if (choice.source == i) choice = *next++;
            }
        }
        return result;
    }

    bool fail(const QString& error) {
        if (out_.error.isEmpty()) out_.error = error;
        return false;
    }

    bool prepare(const Choice& choice) {
        const auto i = choice.source;
        if (i < 0 || i >= sources_.size() || choice.row < 0 || choice.row >= sources_.at(i).rows.size()
            || chosen_[i].contains(choice.row)) return fail(tr("Select each source row at most once."));
        chosen_[i].insert(choice.row);
        const auto& row = sources_.at(i).rows.at(choice.row);
        if (row.kind == Row::Reference) return fail(tr("This item is for reference only."));
        if ((row.kind == Row::Report) != (choice.use == Choice::Attachment))
            return fail(tr("Attach the advisory report to a local check."));
        if (row.kind == Row::Definition && choice.use != Choice::Step)
            return fail(tr("Import the step before changing its type."));
        const auto title = choice.text.isNull() ? row.title : choice.text;
        if (!handoffFormat::safeText(title) || title.trimmed().isEmpty() || title.toUcs4().size() > Limits::kText)
            return fail(tr("Source %1, line %2 · Enter one line of up to 1,024 characters.").arg(i + 1).arg(row.line));
        if (workflowSensitive(title)) return fail(tr("Remove possible credentials before continuing."));
        auto& note = out_.notes.sources[i];
        --note.excluded;
        note.lines.append(row.line);
        if (title != row.title || !choice.id.isEmpty()) ++note.rewritten;
        if (row.kind == Row::Instruction) {
            const auto key = workflow::ruleKey(title);
            if (instructions_.contains(key)) out_.differences.append(tr("Source %1, line %2 · Check for a conflicting instruction.").arg(i + 1).arg(row.line));
            instructions_.insert(key);
        }
        if (choice.use == Choice::Goal || choice.use == Choice::Criterion || choice.use == Choice::Attachment) {
            if (row.kind == Row::Check || row.kind == Row::CiStep) return fail(tr("Name and pair this check locally."));
            additions_.append(choice);
            return true;
        }
        return addStep(choice, row, title);
    }

    bool addStep(const Choice& choice, const Row& row, const QString& title) {
        const auto i = choice.source;
        const auto& source = sources_.at(i);
        auto& plan = out_.plan;
        if (plan.steps.size() >= Limits::kSteps) return fail(tr("steps · Define 1 to 64 steps."));
        WorkflowStep step;
        if (row.kind == Row::Definition) {
            const auto prefix = picks_.prefixes.value(i);
            if (!prefix.isEmpty() && !workflow::validId(prefix)) return fail(tr("Choose a valid prefix for the imported IDs."));
            step = source.plan->steps.at(row.step);
            if (plan.id.isEmpty() && plan.name.isEmpty() && plan.steps.isEmpty() && plan.inputs.isEmpty()) {
                plan.id = source.plan->id;
                plan.name = source.plan->name;
            }
            const auto id = choice.id.isEmpty() ? prefixed(prefix, step.id) : choice.id;
            names_[i].insert(step.id, id);
            step.id = id;
            step.goal = title;
            prefixBindings(step, prefix);
            links_.append({static_cast<int>(plan.steps.size()), i, choice.row});
        } else {
            step.id = choice.id.isEmpty() ? workflowStepId(title, taken_) : choice.id;
            step.goal = title;
            if (row.kind == Row::Check || row.kind == Row::CiStep || choice.use == Choice::Check) {
                step.task = WorkflowCheck{step.id, WorkflowCheck::Mode::Local, {}};
            } else if (choice.use == Choice::Review) step.task = WorkflowHandoff{PartRole::Review, {}, {}};
            if (row.kind == Row::CiStep) {
                jobs_[i][row.job].append(step.id);
                links_.append({static_cast<int>(plan.steps.size()), i, choice.row});
            } else if (row.kind == Row::Manual && picks_.sequential) {
                if (previous_.contains(i)) step.needs.append(previous_.value(i));
                previous_[i] = step.id;
            }
        }
        if (!workflow::validId(step.id)) return fail(tr("Choose a step ID with 1 to 48 lowercase letters, digits and hyphens."));
        if (taken_.contains(step.id)) return fail(tr("Step %1 already exists. Rename the step or add a prefix.").arg(step.id));
        taken_.insert(step.id);
        plan.steps.append(std::move(step));
        return true;
    }

    bool needed(int i, const QString& id) const {
        const auto& source = sources_.at(i);
        if (chosen_[i].size() == source.rows.size()) return true;
        for (const auto& link : links_) {
            if (link.source == i && usesInput(out_.plan.steps.at(link.index), id)) return true;
        }
        return false;
    }

    bool addInputs(int i) {
        const auto& source = sources_.at(i);
        if (!source.plan || !chosen_.contains(i)) return true;
        for (const auto& input : source.plan->inputs) {
            const auto id = prefixed(picks_.prefixes.value(i), input.id);
            if (!needed(i, id)) continue;
            if (inputs_.contains(id)) return fail(tr("Input %1 already exists. Prefix the imported IDs.").arg(id));
            if (!workflow::validId(id)) return fail(tr("Shorten the prefix to fit all imported IDs."));
            if (inputs_.size() >= Limits::kInputs) return fail(tr("inputs · Use at most 16 inputs."));
            inputs_.insert(id);
            out_.plan.inputs.append({id, input.label});
        }
        return true;
    }

    bool connect(const Link& link) {
        auto& step = out_.plan.steps[link.index];
        const auto& row = sources_.at(link.source).rows.at(link.row);
        const bool ci = row.kind == Row::CiStep;
        const auto needs = ci ? row.upstream : step.needs;
        step.needs.clear();
        for (const auto& need : needs) {
            if (ci && jobs_[link.source].contains(need)) step.needs.append(jobs_[link.source].value(need));
            else if (!ci && names_[link.source].contains(need)) step.needs.append(names_[link.source].value(need));
            else {
                const auto gap = tr("%1 requires %2, which was not selected.").arg(step.id, need);
                out_.differences.append(gap);
                if (!picks_.omitMissing) return fail(gap);
            }
        }
        if (step.needs.size() > Limits::kNeeds) return fail(tr("Use at most 16 prerequisites per step."));
        return true;
    }

    bool attach(const Choice& choice) {
        const auto& row = sources_.at(choice.source).rows.at(choice.row);
        const auto text = choice.text.isNull() ? row.title : choice.text;
        for (int index = 0; index < out_.plan.steps.size(); ++index) {
            auto& step = out_.plan.steps[index];
            if (step.id != choice.destination) continue;
            if (choice.use == Choice::Attachment) {
                if (!step.check()) return fail(tr("Attach the advisory report to a local check."));
                auto& note = out_.notes.sources[choice.source];
                const auto& report = sources_.at(choice.source);
                note.reportStep = index;
                note.reported = report.reported;
                note.failed = report.failed;
                note.skipped = report.skipped;
                return true;
            }
            if (choice.use == Choice::Goal) {
                if (!step.goal.isEmpty()) step.goal += u' ';
                step.goal += text;
                return true;
            }
            auto* handoff = std::get_if<WorkflowHandoff>(&step.task);
            if (!handoff) return fail(tr("Add acceptance criteria to a handoff step."));
            if (handoff->criteria.size() >= Limits::kCriteria) return fail(tr("Specify 1 to 32 acceptance criteria."));
            QSet<QString> ids;
            for (const auto& item : std::as_const(handoff->criteria)) ids.insert(item.id);
            const auto id = choice.id.isEmpty() ? workflowStepId(text, ids) : choice.id;
            if (!workflow::validId(id) || ids.contains(id)) return fail(tr("Enter a unique criterion ID."));
            handoff->criteria.append({id, text});
            return true;
        }
        return fail(tr("Select an existing destination step."));
    }

    void exclusions() {
        for (int i = 0; i < sources_.size(); ++i) {
            const auto& note = out_.notes.sources.at(i);
            if (note.excluded) out_.differences.append(tr("Source %1 · %2 items excluded.").arg(i + 1).arg(note.excluded));
            const auto kind = sources_.at(i).kind;
            if (kind == WorkflowSourceKind::Ci || kind == WorkflowSourceKind::Script || kind == WorkflowSourceKind::Command)
                out_.differences.append(tr("Source %1 · Bind a local configuration and verify its environment.").arg(i + 1));
        }
        if (!out_.differences.isEmpty() && !picks_.reviewed) fail(tr("Review and confirm all omitted or changed requirements."));
    }
};

}  // namespace

QString workflowStepId(const QString& title, const QSet<QString>& taken) {
    static const QRegularExpression separators(QStringLiteral("[^a-z0-9]+"));
    QString root = title.toLower().replace(separators, "-");
    if (root.startsWith(u'-')) root.remove(0, 1);
    if (root.isEmpty() || root.front().isDigit()) root.prepend("step-");
    root.truncate(WorkflowLimits::kId);
    if (root.endsWith(u'-')) root.chop(1);
    QString id = root;
    for (int count = 2; taken.contains(id); ++count) {
        const auto suffix = u'-' + QString::number(count);
        id = root.left(WorkflowLimits::kId - suffix.size()) + suffix;
    }
    return id;
}

WorkflowDraft composeWorkflow(const WorkflowDefinition& initial, const QList<WorkflowSource>& sources, const WorkflowSelections& selected) {
    return Composition(sources, selected).merge(initial);
}

QString WorkflowImportNotes::summary() const {
    QStringList result;
    for (qsizetype i = 0; i < sources.size(); ++i) {
        const auto& source = sources.at(i);
        QStringList lines;
        for (int line : source.lines) lines.append(QString::number(line));
        result.append(tr("Source %1 · SHA-256 %2 · lines %3 · %4 excluded · %5 rewritten")
                      .arg(i + 1).arg(QString::fromLatin1(source.digest.toHex()), lines.join(", "))
                      .arg(source.excluded).arg(source.rewritten));
        if (source.reportStep >= 0) {
            result.append(tr("Reference only · imported step %1 · %2 cases, %3 failed, %4 skipped")
                          .arg(source.reportStep + 1).arg(source.reported).arg(source.failed).arg(source.skipped));
        }
    }
    return result.join(u'\n');
}

}  // namespace je
