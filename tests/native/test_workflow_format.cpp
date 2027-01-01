#include "core/WorkflowFormat.h"

#include <QCryptographicHash>
#include <QSaveFile>
#include <QtTest>

using namespace je;

namespace {

QByteArray example(const QString& name) {
    QFile file(QStringLiteral(JEDITOR_WORKFLOW_EXAMPLES "/") + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

QByteArray mini(const QByteArray& extra = {}) {
    return R"j({"format":"jeditor-workflow/1","id":"sample","name":"Sample","steps":[{"kind":"manual","id":"check","goal":"Keep"})j"
        + extra + "]}";
}

WorkflowDefinition sample() {
    return {"sample", "Sample", {}, {{"check", "Keep"}}};
}

}  // namespace

class TestWorkflowFormat : public QObject {
    Q_OBJECT

private slots:
    void checkedInExamples() {
        QVERIFY(QFile::exists(":/licenses/libyaml/License"));
        const auto review = decodeWorkflow(example("review.workflow.json"));
        QVERIFY2(review.plan, qPrintable(review.error));
        QCOMPARE(review.plan->inputs.first().id, "focus");
        QCOMPARE(review.plan->steps.first().handoff()->role, PartRole::Review);
        QCOMPARE(review.plan->steps.last().check()->mode, WorkflowCheck::Mode::Full);
        const auto refund = decodeWorkflow(example("refund.workflow.yaml"));
        QVERIFY2(refund.plan, qPrintable(refund.error));
        QCOMPARE(refund.plan->id, "refund-isolation");
        QCOMPARE(refund.plan->steps.size(), 4);
        QCOMPARE(refund.plan->steps.first().handoff()->scope.last(), "!test_order.py");
        const auto& order = refund.plan->steps.last().check()->order;
        QCOMPARE(order.target, 1);
        QCOMPARE(order.nodes.at(order.target), "test_order.py::test_refund[demo-17]");
        const auto json = encodeWorkflow(*refund.plan);
        const auto decoded = decodeWorkflow(json);
        QVERIFY2(decoded.plan, qPrintable(decoded.error));
        QCOMPARE(workflowDigest(*decoded.plan), workflowDigest(*refund.plan));
        QCOMPARE(encodeWorkflow(*decoded.plan), json);

        const auto markdown = example("format.md");
        const QByteArray begin = "\x60\x60\x60json";
        const auto start = markdown.indexOf(begin) + begin.size();
        const auto mixed = decodeWorkflow(markdown.sliced(start, markdown.indexOf("\x60\x60\x60", start) - start));
        QVERIFY2(mixed.plan, qPrintable(mixed.error));
        QCOMPARE(mixed.plan->steps.size(), 4);
        QCOMPARE(mixed.plan->steps[1].handoff()->criteria.first().id, "links");
        QCOMPARE(mixed.plan->steps.last().check()->mode, WorkflowCheck::Mode::Local);
    }

    void canonicalVersion() {
        const auto read = decodeWorkflow(mini());
        QVERIFY2(read.plan, qPrintable(read.error));
        const QByteArray canonical = R"j({"format":"jeditor-workflow/1","id":"sample","inputs":[],"name":"Sample","steps":[{"goal":"Keep","id":"check","kind":"manual","needs":[]}]})j";
        QCOMPARE(encodeWorkflow(*read.plan), canonical);
        QCOMPARE(workflowDigest(*read.plan), QCryptographicHash::hash(canonical, QCryptographicHash::Sha256));
        const auto refund = decodeWorkflow(example("refund.workflow.yaml"));
        QVERIFY(refund.plan);
        auto changed = *refund.plan;
        changed.steps[2].needs.swapItemsAt(0, 1);
        QCOMPARE(workflowDigest(changed), workflowDigest(*refund.plan));
        std::get<WorkflowCheck>(changed.steps.last().task).order.nodes.swapItemsAt(0, 1);
        QVERIFY(workflowDigest(changed) != workflowDigest(*refund.plan));
        const auto quoted = decodeWorkflow(mini().replace("Keep", R"j(\uD834\uDD1E\/\"\\)j"));
        QVERIFY2(quoted.plan, qPrintable(quoted.error));
        QVERIFY(encodeWorkflow(*quoted.plan).contains(QStringLiteral("𝄞/").toUtf8() + "\\\"\\\\"));
    }

    void strictJson() {
        const auto bom = QByteArray::fromHex("efbbbf");
        QVERIFY(decodeWorkflow(bom + mini()).plan);
        for (const auto& bad : {bom + bom + mini(), mini().replace("Keep", "\xff"), mini().replace("Keep", "\\uD834"),
                                mini().replace("Keep", "\\uDD1E"), mini().replace("Keep", "\\y"), mini() + "{}",
                                mini().replace("\"id\"", "\"id\":\"shadow\",\"\\u0069d\""),
                                mini().replace("Keep", "\t"), mini().replace("Keep", "\\n"), mini().replace("Keep", "\\u202E"),
                                mini(","), mini().replace("\"Keep\"", "true"), mini().replace("\"steps\":", "\"steps\":[],\"steps\":")}) {
            const auto read = decodeWorkflow(bad);
            QVERIFY(!read.plan);
            QVERIFY(!read.error.isEmpty());
        }
        const auto duplicate = decodeWorkflow(mini().replace("\"steps\":", "\"steps\":[],\"steps\":"));
        QVERIFY(duplicate.error.contains("steps"));
    }

    void strictYaml() {
        const auto yaml = example("refund.workflow.yaml");
        for (const auto& bad : {"role: fix\n    role: review", "role: !!str fix", "role: &r fix", "role: *r", "<<: {role: fix}",
                                "role: !anything fix", "role: true", "role: 5", "role: null", "role: [fix]", "role: {x: 1}"}) {
            QVERIFY2(!decodeWorkflow(QByteArray(yaml).replace("role: fix", bad)).plan, bad);
        }
        QVERIFY(!decodeWorkflow(yaml + "\n---\na: b\n").plan);
        QVERIFY(!decodeWorkflow(QByteArray(yaml).replace("\"!test_order.py\"", "!test_order.py")).plan);
        QVERIFY(!decodeWorkflow(QByteArray(yaml).replace("target: 2", "target: \"2\"")).plan);
        QVERIFY(!decodeWorkflow(QByteArray(yaml).replace("target: 2", "target: 2.0")).plan);
        const auto literal = decodeWorkflow("format: jeditor-workflow/1\nid: on\nname: off\nsteps:\n- {kind: manual, id: y, goal: yes}");
        QVERIFY2(literal.plan, qPrintable(literal.error));
        QCOMPARE(literal.plan->name, "off");
        const auto flow = decodeWorkflow("{format: jeditor-workflow/1, id: on, name: off, steps: [{kind: manual, id: y, goal: yes}]}");
        QVERIFY2(flow.plan, qPrintable(flow.error));
        QCOMPARE(workflowDigest(*literal.plan), workflowDigest(*flow.plan));
    }

    void errorsGiveLocations() {
        const auto yaml = example("refund.workflow.yaml");
        const auto require = [&yaml](const QByteArray& key, const QByteArray& change, const QString& location) {
            const auto read = decodeWorkflow(QByteArray(yaml).replace(key, change));
            QVERIFY(!read.plan);
            QVERIFY2(read.error.contains(location), qPrintable(read.error));
        };
        require("workflow/1", "workflow/9", "format");
        require("role: fix", "role: fix\n    run: anything", "steps[0].run");
        require("role: fix", "role: fix\n    permission: true", "steps[0].permission");
        require("role: fix", "role: self", "steps[0].role");
        require("id: regression", "id: cache", "steps[1].id");
        require("target: 2", "target: 3", "steps[3].target");
        require("test_order.py::test_currency", "../test.py::test", "steps[3].order[0]");
        require("billing.py", "../billing.py", "steps[0].scope[0]");
        require("needs: [adopt]", "needs: [adopt, adopt]", "steps[3].needs");
        require("needs: [adopt]", "needs: [missing]", "steps[3].needs");
        require("id: cache", "id: cache\n    needs: [reproduce]", "cache → reproduce → adopt → cache");
        require("id: isolation", "id: isolation\n        run: 1", "steps[0].criteria[0].run");
        require("kind: manual", "kind: manual\n    role: test", "steps[2].role");
    }

    void references() {
        auto plan = sample();
        plan.steps[0].goal = "{{input.x}}";
        plan.steps[0].task = WorkflowHandoff{PartRole::Review, {"a"}, {{"a", "See {{input.x}}"}}};
        const auto issue = workflowProblem(plan);
        QVERIFY(issue.contains("steps[0].goal"));
        QVERIFY(issue.contains("steps[0].criteria[0].text"));
        plan.inputs.append(WorkflowInput{"x", "Focus"});
        QVERIFY(workflowProblem(plan).isEmpty());
        for (const auto& bad : {"{{env.X}}", "{{ input.x }}", "{{input.x}", "{{input.x}}}", "{{input.}}", "}}"}) {
            plan.steps[0].goal = bad;
            QVERIFY2(!workflowProblem(plan).isEmpty(), bad);
        }
        plan.steps[0].goal = "{{input.x}}";
        plan.inputs[0].label = "{{input.x}}";
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan.inputs[0].label = "Focus";
        std::get<WorkflowHandoff>(plan.steps[0].task).scope[0] = "{{input.x}}";
        QVERIFY(!workflowProblem(plan).isEmpty());
    }

    void sizeAndTextBoundaries() {
        auto plan = sample();
        const QString glyph = QStringLiteral("𝄞");
        plan.name = glyph.repeated(120);
        plan.id = QString(48, u'x');
        plan.steps[0].goal = glyph.repeated(1024);
        QVERIFY(workflowProblem(plan).isEmpty());
        plan.steps[0].goal += glyph;
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan.steps[0].goal = "keep";
        plan.name += glyph;
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan.name = "ok";
        plan.id += "y";
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan = sample();
        for (const auto& name : {"", " ", "x\nx", "a\tb", "a\rb", "a\x7f", "a\u2066b", "api_key=unit-test-value"}) {
            plan.name = QString::fromUtf8(name);
            QVERIFY(encodeWorkflow(plan).isEmpty());
            QVERIFY(workflowDigest(plan).isEmpty());
        }
        const auto base = mini();
        const auto full = base + QByteArray(WorkflowLimits::kBytes - base.size(), ' ');
        QVERIFY(decodeWorkflow(full).plan);
        QVERIFY(!decodeWorkflow(full + " ").plan);
        const auto tooDeep = QByteArray(17, '[') + "0" + QByteArray(17, ']');
        const auto over = decodeWorkflow(tooDeep);
        QVERIFY(!over.plan);
        QVERIFY(over.error.contains("16"));
    }

    void collectionBoundaries() {
        auto plan = sample();
        for (int i = 1; i < 64; ++i) plan.steps.append({"step-" + QString::number(i), "Review"});
        for (int i = 0; i < 16; ++i) {
            plan.inputs.append({"input-" + QString::number(i), "Title"});
            plan.steps.last().needs.append(plan.steps.at(i).id);
        }
        WorkflowHandoff handoff;
        for (int i = 0; i < 32; ++i) {
            handoff.scope.append("src/file-" + QString::number(i));
            handoff.criteria.append({"item-" + QString::number(i), "Check"});
        }
        plan.steps[0].task = handoff;
        const QString node = "test_a.py::test";
        plan.steps[1].task = WorkflowCheck{"test", WorkflowCheck::Mode::Ordered, {QStringList(50, node), 49}};
        const auto full = decodeWorkflow(encodeWorkflow(plan));
        QVERIFY2(full.plan, qPrintable(full.error));
        auto invalid = plan;
        invalid.inputs.append(WorkflowInput{"last", "Extra"});
        QVERIFY(workflowProblem(invalid).contains("inputs"));
        invalid = plan;
        invalid.steps.append(WorkflowStep{"last", "Extra"});
        QVERIFY(workflowProblem(invalid).contains("steps"));
        invalid = plan;
        invalid.steps.last().needs.append("step-16");
        QVERIFY(workflowProblem(invalid).contains("needs"));
        invalid = plan;
        std::get<WorkflowHandoff>(invalid.steps[0].task).scope.append("last");
        QVERIFY(workflowProblem(invalid).contains("scope"));
        invalid = plan;
        std::get<WorkflowHandoff>(invalid.steps[0].task).criteria.append(WorkflowCriterion{"last", "Extra"});
        QVERIFY(workflowProblem(invalid).contains("criteria"));
        invalid = plan;
        std::get<WorkflowCheck>(invalid.steps[1].task).order.nodes.append(node);
        QVERIFY(workflowProblem(invalid).contains("order"));
        invalid = plan;
        for (auto& step : invalid.steps) step.goal = QStringLiteral("𝄞").repeated(1024);
        QVERIFY(encodeWorkflow(invalid).isEmpty());
        QVERIFY(workflowProblem(invalid).contains("256"));
    }

    void rejectIrrelevantFields() {
        auto plan = sample();
        plan.steps[0].task = WorkflowHandoff{PartRole::Self, {"src/"}, {{"one", "check"}}};
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan.steps[0].task = WorkflowCheck{"run", WorkflowCheck::Mode::Full, {{"test_a.py::test"}, 0}};
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan.steps[0].task = WorkflowCheck{"run", WorkflowCheck::Mode::Ordered, {{"test_a.py::test"}, 0, {0}}};
        QVERIFY(!workflowProblem(plan).isEmpty());
        plan.steps[0].task = WorkflowCheck{"run", WorkflowCheck::Mode::Ordered, {{"test_a.py::test", "test_a.py::test"}, 1}};
        const auto reread = decodeWorkflow(encodeWorkflow(plan));
        QVERIFY(reread.plan);
        QCOMPARE(reread.plan->steps[0].check()->order.nodes.size(), 2);
        QCOMPARE(reread.plan->steps[0].check()->order.target, 1);
    }

    void projectPaths() {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        auto plan = sample();
        plan.steps[0].task = WorkflowHandoff{PartRole::Fix, {"!future/file.py", "src/"}, {{"one", "check"}}};
        QVERIFY(workflowProblem(plan, project.path()).isEmpty());
        auto& rule = std::get<WorkflowHandoff>(plan.steps[0].task).scope.first();
        for (const auto& invalid : {"!", "!../file", "a\\b", "a:b", "/tmp/a", "./x", "a//b", "a/../b", "*.py", "src/?", ".git/a", "CON"}) {
            rule = invalid;
            QVERIFY2(!workflowProblem(plan, project.path()).isEmpty(), invalid);
        }
        QSaveFile file(project.filePath("a"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.commit());
        rule = "a/missing";
        QVERIFY(!workflowProblem(plan, project.path()).isEmpty());
#ifndef Q_OS_WIN
        QTemporaryDir outside;
        QVERIFY(QFile::link(outside.path(), project.filePath("linked")));
        rule = "linked/missing";
        QVERIFY(!workflowProblem(plan, project.path()).isEmpty());
#endif
    }
};

QTEST_GUILESS_MAIN(TestWorkflowFormat)
#include "test_workflow_format.moc"
