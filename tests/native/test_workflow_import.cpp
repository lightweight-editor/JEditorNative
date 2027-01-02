#include "core/WorkflowImport.h"
#include "core/WorkflowEdit.h"

#include <QSaveFile>
#include <QtTest>
#include <algorithm>

using namespace je;

namespace {

using Type = WorkflowSourceKind;
using Row = WorkflowCandidate;
using Choice = WorkflowChoice;

WorkflowSource source(const QByteArray& bytes, Type kind = Type::Auto) {
    return inspectWorkflowSource(bytes, kind);
}

bool save(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

int rowOf(const WorkflowSource& input, const QString& title) {
    for (int i = 0; i < input.rows.size(); ++i) {
        if (input.rows.at(i).title == title) return i;
    }
    return -1;
}

WorkflowSource example(const QString& name) {
    return readWorkflowSource(QStringLiteral(JEDITOR_WORKFLOW_EXAMPLES "/") + name, Type::Auto);
}

}  // namespace

class TestWorkflowImport : public QObject {
    Q_OBJECT

private slots:
    void editReferencesAndPreview() {
        const auto input = example("review.workflow.json");
        QVERIFY(input.plan);
        auto plan = *input.plan;
        std::get<WorkflowHandoff>(plan.steps[0].task).criteria[0].text = "{{input.focus}}";
        QVERIFY(renameWorkflowInput(plan, 0, "focus-area"));
        QVERIFY(plan.steps[0].goal.contains("{{input.focus-area}}"));
        QCOMPARE(plan.steps[0].handoff()->criteria[0].text, "{{input.focus-area}}");
        QVERIFY(!renameWorkflowStep(plan, 0, plan.steps.at(1).id));
        QVERIFY(renameWorkflowStep(plan, 0, "inspection"));
        QCOMPARE(plan.steps[1].needs, QStringList{"inspection"});
        QCOMPARE(insertWorkflowStep(plan, 0, WorkflowInsert::Split), 1);
        QCOMPARE(plan.steps[1].needs, QStringList{"inspection"});
        QCOMPARE(plan.steps[2].needs, QStringList{"inspection-next"});
        QVERIFY(!removeWorkflowStep(plan, 1, false));
        plan.steps[1].goal = "Check each reply";
        QCOMPARE(insertWorkflowStep(plan, 0, WorkflowInsert::Copy), 1);
        plan.steps.move(0, 3);
        const auto preview = previewWorkflow(plan, {}, {input});
        QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
        QCOMPARE(preview.stages.size(), 3);
        QCOMPARE(preview.stages.at(0), QStringList({"inspection-copy", "inspection"}));
        QCOMPARE(preview.stages.at(2), QStringList{"tests"});
        QCOMPARE(affectedWorkflowSteps(plan, 3), QStringList({"inspection-next", "tests"}));
        QVERIFY(removeWorkflowStep(plan, 1, true));
        QVERIFY(plan.steps.at(1).needs.isEmpty());
        QVERIFY(!previewWorkflow(plan, {}).json.isEmpty());
    }

    void listsAndInstructions() {
        const auto list = source("# Readme\n- [x] Check scope\n- [ ] Ask for review\n2. Last\n");
        QVERIFY2(list.error.isEmpty(), qPrintable(list.error));
        const int first = rowOf(list, "Check scope");
        const int last = rowOf(list, "Last");
        QVERIFY(first >= 0 && last >= 0);
        QCOMPARE(list.rows.at(first).line, 2);
        WorkflowSelections selection{{{0, last}, {0, first}}};
        auto draft = composeWorkflow({}, {list}, selection);
        QVERIFY(!draft.error.isEmpty());
        selection.reviewed = true;
        draft = composeWorkflow({}, {list}, selection);
        QVERIFY2(draft.error.isEmpty(), qPrintable(draft.error));
        QCOMPARE(draft.plan.steps[0].goal, "Last");
        QCOMPARE(draft.plan.steps[1].needs, QStringList{draft.plan.steps[0].id});
        QVERIFY(!draft.plan.steps[1].check());
        selection.sequential = false;
        QVERIFY(composeWorkflow({}, {list}, selection).plan.steps[1].needs.isEmpty());

        const auto rules = source("---\nname: hidden\n---\n# Policy\n- Review every change\n- [Link](file.md)\n"
                                  "~~~\n- fake command\n~~~\n## Tools\n- fetch\n", Type::Instructions);
        QVERIFY2(rules.error.isEmpty(), qPrintable(rules.error));
        const int rule = rowOf(rules, "Review every change");
        QVERIFY(rule >= 0);
        QCOMPARE(rules.rows[rule].group, "Policy");
        for (const auto& row : rules.rows) {
            if (row.kind != Row::Instruction) continue;
            QVERIFY(!row.title.contains("hidden"));
            QVERIFY(!row.title.contains("Link"));
            QVERIFY(!row.title.contains("fake"));
            QVERIFY(!row.title.contains("fetch"));
        }
        const auto agents = example("../../AGENTS.md");
        QVERIFY2(agents.error.isEmpty(), qPrintable(agents.error));
        QCOMPARE(agents.kind, Type::Instructions);
        QVERIFY(std::any_of(agents.rows.cbegin(), agents.rows.cend(), [](const Row& row) {
            return row.kind == Row::Instruction && row.title.contains("README") && !row.group.isEmpty();
        }));
        const auto skill = inspectWorkflowSource("---\nname: example\n---\n# Review\nCheck links", Type::Auto, "SKILL.md");
        QCOMPARE(skill.kind, Type::Instructions);
        QCOMPARE(rowOf(skill, "Check links"), 1);
        QCOMPARE(skill.rows.last().group, "Review");
    }

    void skillToolSubsectionsStayInTheSource() {
        const auto skill = inspectWorkflowSource("# Review\n- Check output\n## Tools\n### Files\n- List folders\n"
                                                 "#### Tools\n- Locate\n### Reports\n- Export\n## Checks\n- Run tests\n"
                                                 "### 可用工具\n#### Search\n- Find\n# Summary\n- Record results\n",
                                                 Type::Auto, "SKILL.md");
        QVERIFY2(skill.error.isEmpty(), qPrintable(skill.error));
        QCOMPARE(skill.kind, Type::Instructions);
        QStringList selected;
        for (const auto& row : skill.rows) {
            if (row.kind == Row::Instruction) selected.append(row.title);
        }
        QCOMPARE(selected, QStringList({"Check output", "Run tests", "Record results"}));
        const int checks = rowOf(skill, "Run tests");
        QVERIFY(checks >= 0);
        QCOMPARE(skill.rows[checks].line, 11);
        QCOMPARE(skill.rows[checks].group, "Checks");

        const auto list = source("## Tools\n### Files\n- List folders\n", Type::Markdown);
        const int item = rowOf(list, "List folders");
        QVERIFY(item >= 0);
        QCOMPARE(list.rows[item].kind, Row::Manual);
    }

    void codeExamplesDoNotChangeTheSkillSection_data() {
        QTest::addColumn<QByteArray>("example");
        QTest::newRow("heading") << QByteArray("    # Tools");
        QTest::newRow("tab") << QByteArray("\t# Example");
        QTest::newRow("mixed indentation") << QByteArray(" \t## Tools");
        QTest::newRow("fence") << QByteArray("    ~~~");
    }

    void codeExamplesDoNotChangeTheSkillSection() {
        QFETCH(QByteArray, example);
        const auto skill = inspectWorkflowSource("# Review\n\n" + example + "\n\n- Check output\n", Type::Auto, "SKILL.md");
        QVERIFY2(skill.error.isEmpty(), qPrintable(skill.error));
        QCOMPARE(skill.rows.size(), 2);
        QCOMPARE(skill.rows.first().kind, Row::Reference);
        QCOMPARE(skill.rows.last().kind, Row::Instruction);
        QCOMPARE(skill.rows.last().title, "Check output");
        QCOMPARE(skill.rows.last().line, 5);
        QCOMPARE(skill.rows.last().group, "Review");
    }

    void skillFencesPreserveSourceLineNumbers() {
        const auto skill = inspectWorkflowSource("---\r\nname: example\r\n---\r\n\r\n# Review\r\n~~~~text\r\n"
                                                 "~~~\r\n## Tools\r\n~~~~ with text\r\n- Example\r\n"
                                                 "    ~~~~\r\n- Still an example\r\n~~~~~\r\n\r\n- Check output",
                                                 Type::Auto, "SKILL.md");
        QVERIFY2(skill.error.isEmpty(), qPrintable(skill.error));
        QCOMPARE(skill.rows.size(), 3);
        QCOMPARE(skill.rows[1].kind, Row::Reference);
        QCOMPARE(skill.rows[1].line, 6);
        QCOMPARE(skill.rows.last().kind, Row::Instruction);
        QCOMPARE(skill.rows.last().group, "Review");
        QCOMPARE(skill.rows.last().title, "Check output");
        QCOMPARE(skill.rows.last().line, 15);
    }

    void portableAndBranches() {
        const auto refund = example("refund.workflow.yaml");
        QVERIFY2(refund.plan, qPrintable(refund.error));
        WorkflowSelections pick;
        for (int i = 0; i < refund.rows.size(); ++i) pick.choices.append(Choice{0, i});
        const auto full = composeWorkflow({}, {refund}, pick);
        QVERIFY2(full.error.isEmpty(), qPrintable(full.error));
        QCOMPARE(workflowDigest(full.plan), workflowDigest(*refund.plan));
        auto reverse = pick;
        std::reverse(reverse.choices.begin(), reverse.choices.end());
        const auto reversed = composeWorkflow({}, {refund}, reverse);
        QVERIFY2(reversed.error.isEmpty(), qPrintable(reversed.error));
        QCOMPARE(workflowDigest(reversed.plan), workflowDigest(*refund.plan));
        pick.choices.removeAt(1);
        pick.reviewed = true;
        QVERIFY(!composeWorkflow({}, {refund}, pick).error.isEmpty());
        pick.omitMissing = true;
        pick.choices[0].id = "primary";
        const auto branch = composeWorkflow({}, {refund}, pick);
        QVERIFY2(branch.error.isEmpty(), qPrintable(branch.error));
        QCOMPARE(branch.plan.steps[1].needs, QStringList{"primary"});
        QVERIFY(!branch.differences.isEmpty());
        QVERIFY(workflowProblem(branch.plan).isEmpty());

        const auto review = example("review.workflow.json");
        QVERIFY(review.plan);
        WorkflowSelections merge{{{0, 0}, {0, 1}}};
        QVERIFY(!composeWorkflow(*review.plan, {review}, merge).error.isEmpty());
        merge.prefixes[0] = "again";
        const auto both = composeWorkflow(*review.plan, {review}, merge);
        QVERIFY2(both.error.isEmpty(), qPrintable(both.error));
        QCOMPARE(both.plan.id, review.plan->id);
        QCOMPARE(both.plan.steps.size(), 4);
        QCOMPARE(both.plan.inputs[1].id, "again-focus");
        QVERIFY(both.plan.steps[2].goal.contains("{{input.again-focus}}"));
        QCOMPARE(both.plan.steps[3].needs, QStringList{"again-review"});
        QCOMPARE(both.plan.steps[3].check()->slot, "again-refund-tests");
        QVERIFY(workflowProblem(both.plan).isEmpty());
    }

    void inertCommands() {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const auto path = project.filePath("my-script.sh");
        const auto marker = project.filePath("should-never-exist");
        const auto command = QStringLiteral("echo untrusted > \"%1\"").arg(marker).toUtf8();
        QVERIFY(save(path, command));
        const auto script = readWorkflowSource(path, Type::Auto);
        const auto cli = source(command, Type::Command);
        QVERIFY2(script.error.isEmpty(), qPrintable(script.error));
        QVERIFY2(cli.error.isEmpty(), qPrintable(cli.error));
        WorkflowSelections pick{{{0, 0, Choice::Check}, {1, 0, Choice::Check, "lint", "Check translations"}}};
        pick.reviewed = true;
        auto draft = composeWorkflow({}, {script, cli}, pick);
        QVERIFY2(draft.error.isEmpty(), qPrintable(draft.error));
        draft.plan.id = "tests";
        draft.plan.name = "Tests";
        const auto bytes = encodeWorkflow(draft.plan);
        QVERIFY(!bytes.isEmpty());
        QVERIFY(!bytes.contains("untrusted"));
        QVERIFY(!bytes.contains("should-never-exist"));
        QVERIFY(!bytes.contains(project.path().toUtf8()));
        QVERIFY(!draft.notes.summary().contains("untrusted"));
        QCOMPARE(draft.plan.steps.last().check()->slot, "lint");
        QVERIFY(!QFileInfo::exists(marker));
        QVERIFY(verifyWorkflowSources({script, cli}).isEmpty());
        QVERIFY(save(path, command + " changed"));
        QVERIFY(!verifyWorkflowSources({script, cli}).isEmpty());
        QVERIFY(!QFileInfo::exists(marker));
    }

    void structuredLists() {
        const auto input = source(R"j({"tasks":[{"title":"Review","other":"Details","run":"private"},{"title":"Recheck"}]})j");
        QVERIFY2(input.error.isEmpty(), qPrintable(input.error));
        const int first = rowOf(input, "Review");
        const int second = rowOf(input, "Recheck");
        QVERIFY(first >= 0 && second >= 0);
        QCOMPARE(input.rows[first].group, input.rows[second].group);
        QVERIFY(input.rows[first].field.contains("tasks[0].title"));
        for (const auto& row : input.rows) QVERIFY(row.title != "private");
        const auto y = source("topics:\n  - Alpha\n  - Bravo", Type::Yaml);
        QVERIFY2(y.error.isEmpty(), qPrintable(y.error));
        QVERIFY(rowOf(y, "Bravo") >= 0);
        for (const auto& bad : {"{\"format\":\"jeditor-workflow/2\",\"steps\":[\"x\"]}",
                                "{\"format\":true,\"items\":[\"x\"]}", "{\"items\":[1],\"items\":[2]}",
                                "{\"items\":[\"abc\"],\"$ref\":\"http://invalid.test/\"}"}) {
            QVERIFY(!source(bad).error.isEmpty());
        }
        QVERIFY(!source("format: jeditor-workflow/1\nsteps: [x]", Type::Yaml).error.isEmpty());
    }

    void detectPortableSyntax() {
        const auto flow = QByteArray("{format: jeditor-workflow/1, id: quick, name: Quick, steps: [{id: review, kind: manual, goal: Review}]}");
        const auto yaml = source(flow);
        QVERIFY2(yaml.plan, qPrintable(yaml.error));
        QCOMPARE(yaml.kind, Type::Yaml);
        QVERIFY(!source(flow, Type::Json).error.isEmpty());
        const auto bad = QByteArray("'format': jeditor-workflow/2\nitems:\n- unrelated");
        QVERIFY(!source(bad).error.isEmpty());
        QVERIFY(!inspectWorkflowSource(bad, Type::Auto, "example.md").error.isEmpty());
        const auto md = source("# Prose\n~~~\nformat: example\n~~~\n- [ ] Review");
        QVERIFY2(md.error.isEmpty(), qPrintable(md.error));
        QCOMPARE(md.kind, Type::Markdown);
    }

    void ciKeepsStaticNeedsOnly() {
        const auto ci = source("on: push\njobs:\n  build:\n    steps:\n      - name: Compile\n        run: private-command\n"
                               "  tests:\n    needs: [build]\n    runs-on: linux\n    if: always()\n    strategy:\n      matrix: [1]\n"
                               "    steps:\n      - name: Unit tests\n        uses: private-action\n      - name: More tests\n"
                               "        run: command\n", Type::Yaml);
        QVERIFY2(ci.error.isEmpty(), qPrintable(ci.error));
        const int build = rowOf(ci, "Compile");
        const int tests = rowOf(ci, "Unit tests");
        const int more = rowOf(ci, "More tests");
        QVERIFY(build >= 0 && tests >= 0 && more >= 0);
        QCOMPARE(ci.rows[tests].upstream, QStringList{"build"});
        QStringList omitted;
        for (const auto& row : ci.rows) {
            if (row.kind == Row::Decision) omitted.append(row.field);
        }
        const auto labels = omitted.join("\n");
        for (const auto& field : {"if", "strategy", "uses", "run", "runs-on"}) QVERIFY(labels.contains(field));
        WorkflowSelections picks{{{0, tests}, {0, more}, {0, build}}};
        QVERIFY(!composeWorkflow({}, {ci}, picks).error.isEmpty());
        picks.reviewed = true;
        const auto draft = composeWorkflow({}, {ci}, picks);
        QVERIFY2(draft.error.isEmpty(), qPrintable(draft.error));
        QCOMPARE(draft.plan.steps[0].needs, QStringList{"compile"});
        QCOMPARE(draft.plan.steps[1].needs, QStringList{"compile"});
        QVERIFY(draft.plan.steps[0].check());
        QVERIFY(!draft.plan.steps[0].goal.contains("command"));
        picks.choices.removeLast();
        QVERIFY(!composeWorkflow({}, {ci}, picks).error.isEmpty());
        picks.omitMissing = true;
        const auto reduced = composeWorkflow({}, {ci}, picks);
        QVERIFY(reduced.error.isEmpty());
        QVERIFY(!reduced.differences.isEmpty());
    }

    void mixedAndAdvisory() {
        const auto list = source("- [x] Check scope\n- [ ] Review docs\n");
        const auto rules = source("# Docs\n- Check anchors\n", Type::Instructions);
        const auto ci = readWorkflowSource(QStringLiteral(JEDITOR_WORKFLOW_EXAMPLES "/../../.github/workflows/linux.yml"), Type::Auto);
        QVERIFY2(ci.error.isEmpty(), qPrintable(ci.error));
        const auto cli = source("echo raw-translation-check", Type::Command);
        const auto report = source("<testsuite><testcase name=\"secret-case\"><failure>not shared</failure></testcase>"
                                   "<testcase name=\"ok\"/><testcase name=\"skip\"><skipped/></testcase></testsuite>", Type::Report);
        QVERIFY2(report.error.isEmpty(), qPrintable(report.error));
        QCOMPARE(report.reported, 3);
        QCOMPARE(report.failed, 1);
        QCOMPARE(report.skipped, 1);
        WorkflowSelections picks{{{0, rowOf(list, "Check scope"), Choice::Step, "scope"},
                                  {0, rowOf(list, "Review docs"), Choice::Review, "review"},
                                  {1, rowOf(rules, "Check anchors"), Choice::Criterion, "anchors", {}, "review"},
                                  {2, rowOf(ci, "Python tests"), Choice::Check, "tests"},
                                  {3, 0, Choice::Check, "translations", "Check translations"},
                                  {4, 0, Choice::Attachment, {}, {}, "tests"}}};
        picks.reviewed = true;
        auto draft = composeWorkflow({}, {list, rules, ci, cli, report}, picks);
        QVERIFY2(draft.error.isEmpty(), qPrintable(draft.error));
        QCOMPARE(draft.plan.steps.size(), 4);
        auto& review = std::get<WorkflowHandoff>(draft.plan.steps[1].task);
        QCOMPARE(review.criteria.first().text, "Check anchors");
        review.scope = {"README.md"};
        draft.plan.id = "docs";
        draft.plan.name = "Docs";
        QCOMPARE(draft.notes.sources.last().reportStep, 2);
        QCOMPARE(draft.notes.sources.last().reported, 3);
        const auto bytes = encodeWorkflow(draft.plan);
        QVERIFY2(!bytes.isEmpty(), qPrintable(workflowProblem(draft.plan)));
        for (const auto& raw : {"secret-case", "not shared", "raw-translation-check", "runs-on", "testcase"}) {
            QVERIFY(!bytes.contains(raw));
            QVERIFY(!draft.notes.summary().contains(raw));
        }
        QVERIFY(!source("<!DOCTYPE root><testsuite/>", Type::Report).error.isEmpty());
        QVERIFY(!source("<testsuite><testcase>", Type::Report).error.isEmpty());
    }

    void limitsAndSecrets() {
        const auto valid = source("- [ ] OK");
        QList<WorkflowSource> batch(WorkflowLimits::kSources, valid);
        QVERIFY(workflowSourceProblem(batch).isEmpty());
        batch.append(valid);
        QVERIFY(!workflowSourceProblem(batch).isEmpty());
        batch = QList<WorkflowSource>(4, source(QByteArray(WorkflowLimits::kBytes, 'a'), Type::Command));
        QVERIFY(workflowSourceProblem(batch).isEmpty());
        batch.append(valid);
        QVERIFY(!workflowSourceProblem(batch).isEmpty());
        for (const auto& bad : {QByteArray(WorkflowLimits::kBytes + 1, 'a'), QByteArray("TOKEN=example"), QByteArray("abc\xff")}) {
            const auto input = source(bad, Type::Command);
            QVERIFY(!input.error.isEmpty());
            QVERIFY(input.original.isEmpty());
            QVERIFY(input.rows.isEmpty());
        }
    }
};

QTEST_GUILESS_MAIN(TestWorkflowImport)
#include "test_workflow_import.moc"
