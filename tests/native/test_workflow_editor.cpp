#include "ChooseDialogFile.h"

#include "core/JsonTranslator.h"
#include "core/WorkflowEdit.h"
#include "ui/WorkflowEditor.h"
#include "ui/WorkflowRows.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QFontDatabase>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <QtTest>

#include <algorithm>

using namespace je;

namespace {

QByteArray example(const QString& name) {
    QFile file(QStringLiteral(JEDITOR_WORKFLOW_EXAMPLES "/") + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool save(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

void snapshot(QWidget* window, const QString& name) {
    const auto folder = qEnvironmentVariable("JEDITOR_WORKFLOW_SHOTS");
    if (folder.isEmpty()) return;
    QSaveFile file(QDir(folder).filePath(name + ".png"));
    if (file.open(QIODevice::WriteOnly) && window->grab().save(&file, "PNG")) file.commit();
}

QPushButton* button(QWidget* widget, const QString& name) {
    return widget->findChild<QPushButton*>(name);
}

void duringDialog(const QString& name, const std::function<void(QDialog*)>& inspect) {
    QTimer::singleShot(1, qApp, [name, inspect] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto cleanup = qScopeGuard([dialog] {
            if (dialog->isVisible()) dialog->reject();
            // 內層 qWait 可消耗關窗事件。喚醒外層對話框，避免等到下個作業系統事件。
            // Nested qWait can consume the close event. Wake the outer dialog loop explicitly.
            QMetaObject::invokeMethod(qApp, [] {}, Qt::QueuedConnection);
        });
        QCOMPARE(dialog->objectName(), name);
        inspect(dialog);
    });
}

void paste(QDialog* picker, const QString& text) {
    duringDialog("workflowPasteDialog", [text](QDialog* dialog) {
        dialog->findChild<QPlainTextEdit*>("workflowPasteText")->setPlainText(text);
        button(dialog, "workflowPasteOk")->click();
    });
    button(picker, "workflowPaste")->click();
}

void review(QDialog* editor) {
    auto* confirm = button(editor, "workflowConfirm");
    QVERIFY(confirm && confirm->isEnabled());
    confirm->click();
    QTRY_VERIFY(confirm->isEnabled());
    QVERIFY(!editor->findChild<QPlainTextEdit*>("workflowJson")->toPlainText().isEmpty());
}

void accept(QDialog* editor) {
    button(editor, "workflowConfirm")->click();
    QTRY_VERIFY(!editor->isVisible());
}

void continueImport(QDialog* picker) {
    button(picker, "workflowSelectRows")->click();
    auto* next = button(picker, "workflowContinue");
    QVERIFY(next->isEnabled());
    next->click();
    QTRY_VERIFY(!picker->isVisible());
}

}  // namespace

class TestWorkflowEditor : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(i18n);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#ifdef Q_OS_WIN
        const auto font = QDir(qEnvironmentVariable("WINDIR")).filePath("Fonts/msjh.ttc");
        const auto families = QFontDatabase::applicationFontFamilies(QFontDatabase::addApplicationFont(font));
        if (!families.isEmpty()) qApp->setFont(QFont(families.first(), 10));
#endif
    }

    void selectionSurvivesSourceChanges() {
        workflowUi::Rows rows;
        const auto first = inspectWorkflowSource("- [ ] First", WorkflowSourceKind::Markdown);
        const auto second = inspectWorkflowSource("- [x] Second\n- [ ] Last", WorkflowSourceKind::Markdown);
        rows.append({first, second});
        rows.checkRows({0}, true);
        rows.activate(1);
        rows.checkRows({1, 0}, true);
        auto choice = rows.choice(0);
        choice.text = "changed";
        rows.update(choice);
        rows.setPrefix("x");
        rows.activate(0);
        rows.removeCurrent();
        QCOMPARE(rows.active(), 0);
        QCOMPARE(rows.prefix(), "x");
        QVERIFY(rows.checked(0));
        QCOMPARE(rows.selections().choices.size(), 2);
        QCOMPARE(rows.selections().choices.first().row, 1);
        QCOMPARE(rows.selections().choices.last().text, "changed");
        QCOMPARE(rows.selections().choices.last().source, 0);
    }

    void blankAndInputs() {
        duringDialog("workflowEditor", [](QDialog* editor) {
            editor->findChild<QLineEdit*>("workflowId")->setText("audit");
            editor->findChild<QLineEdit*>("workflowName")->setText("Audit");
            button(editor, "workflowAddStep")->click();
            editor->findChild<QPlainTextEdit*>("workflowGoal")->setPlainText("Read {{input.input}}");
            auto* tabs = editor->findChild<QTabWidget*>("workflowEditorTabs");
            auto* inputs = editor->findChild<QTableWidget*>("workflowInputs");
            tabs->setCurrentIndex(tabs->count() - 2);
            button(editor, "workflowAddInput")->click();
            QCOMPARE(inputs->rowCount(), 1);
            auto* label = inputs->findChild<QLineEdit*>();
            QVERIFY(label);
            label->setText("Your topic");
            QTest::keyClick(label, Qt::Key_Return);
            inputs->item(0, 0)->setText("focus");
            review(editor);
            const auto json = editor->findChild<QPlainTextEdit*>("workflowJson")->toPlainText();
            QVERIFY(json.contains("{{input.focus}}"));
            accept(editor);
        });
        const auto plan = editWorkflow(nullptr, {}, {}, false);
        QVERIFY(plan);
        QCOMPARE(plan->inputs.first().label, "Your topic");
        QCOMPARE(plan->steps.first().goal, "Read {{input.focus}}");
    }

    void importCancelAndEdit() {
        const auto bytes = example("review.workflow.json");
        const auto input = decodeWorkflow(bytes);
        QVERIFY(input.plan);
        WorkflowImportNotes notes;
        std::optional<WorkflowDefinition> original;
        duringDialog("workflowPicker", [bytes](QDialog* picker) {
            paste(picker, QString::fromUtf8(bytes));
            auto* table = picker->findChild<QTableView*>("workflowSourceItems");
            QTRY_COMPARE(table->model()->rowCount(), 2);
            auto* search = picker->findChild<QLineEdit*>("workflowSourceSearch");
            search->setText("steps[1]");
            QCOMPARE(table->model()->rowCount(), 1);
            search->clear();
            snapshot(picker, "picker");
            continueImport(picker);
            duringDialog("workflowEditor", [](QDialog* editor) {
                editor->findChild<QLineEdit*>("workflowName")->setText("Edited");
                auto* id = editor->findChild<QLineEdit*>("workflowStepId");
                id->setText("second-look");
                QVERIFY(QMetaObject::invokeMethod(id, "editingFinished"));
                auto* steps = editor->findChild<QListWidget*>("workflowSteps");
                steps->setFocus();
                QTest::keyClick(steps, Qt::Key_Down, Qt::AltModifier);
                QTRY_COMPARE(steps->currentRow(), 1);
                review(editor);
                snapshot(editor, "preview");
                accept(editor);
            });
        });
        const auto plan = editWorkflow(nullptr, {}, {}, true, &notes, &original);
        QVERIFY(plan);
        QVERIFY(original);
        QCOMPARE(workflowDigest(*original), workflowDigest(*input.plan));
        QCOMPARE(plan->name, "Edited");
        QCOMPARE(plan->steps.first().needs, QStringList{"second-look"});
        QCOMPARE(notes.sources.size(), 1);
        const auto summary = notes.summary();
        duringDialog("workflowPicker", [](QDialog*) {});
        QVERIFY(!editWorkflow(nullptr, {}, {}, true, &notes, &original));
        QCOMPARE(notes.summary(), summary);
        QCOMPARE(workflowDigest(*original), workflowDigest(*input.plan));
    }

    void pendingDecisionAndRewrite() {
        duringDialog("workflowPicker", [](QDialog* picker) {
            auto* type = picker->findChild<QComboBox*>("workflowSourceType");
            type->setCurrentIndex(type->findData(static_cast<int>(WorkflowSourceKind::Command)));
            paste(picker, "echo original-invocation");
            auto* table = picker->findChild<QTableView*>("workflowSourceItems");
            QTRY_COMPARE(table->model()->rowCount(), 1);
            table->setCurrentIndex(table->model()->index(0, 0));
            QTest::keyClick(table, Qt::Key_Space);
            auto* next = button(picker, "workflowContinue");
            QVERIFY(!next->isEnabled());
            auto* purpose = picker->findChild<QLineEdit*>("workflowText");
            QTest::keyClicks(purpose, "Check translations");
            auto* ack = picker->findChild<QCheckBox*>("workflowReviewChanges");
            QTRY_VERIFY(ack->isVisible());
            ack->click();
            QVERIFY(next->isEnabled());
            QTest::keyClicks(purpose, " again");
            QVERIFY(!next->isEnabled());
            ack->click();
            next->click();
            QTRY_VERIFY(!picker->isVisible());
            duringDialog("workflowEditor", [](QDialog* editor) {
                editor->findChild<QLineEdit*>("workflowId")->setText("language");
                editor->findChild<QLineEdit*>("workflowName")->setText("Language");
                review(editor);
                accept(editor);
            });
        });
        const auto plan = editWorkflow(nullptr, {}, {}, true);
        QVERIFY(plan);
        QVERIFY(plan->steps.first().check());
        QVERIFY(!encodeWorkflow(*plan).contains("original-invocation"));
    }

    void selectingAWholeSkillKeepsToolsOutOfTheHandoff() {
        const auto skill = inspectWorkflowSource("## Tools\n### Files\n- List folders\n## Review\n- Check headings\n",
                                                 WorkflowSourceKind::Auto, "SKILL.md");
        QVERIFY2(skill.error.isEmpty(), qPrintable(skill.error));
        workflowUi::Rows rows;
        rows.append({skill});
        QList<int> all;
        for (int i = 0; i < rows.rowCount(); ++i) all.append(i);
        rows.checkRows(all, true);
        auto selection = rows.selections();
        QCOMPARE(selection.choices.size(), 1);
        auto& choice = selection.choices.first();
        choice.use = WorkflowChoice::Criterion;
        choice.destination = "review";
        selection.reviewed = true;

        const auto input = decodeWorkflow(example("review.workflow.json"));
        QVERIFY(input.plan);
        const auto draft = composeWorkflow(*input.plan, {skill}, selection);
        QVERIFY2(draft.error.isEmpty(), qPrintable(draft.error));
        const auto* handoff = draft.plan.steps.first().handoff();
        QVERIFY(handoff);
        QCOMPARE(handoff->criteria.size(), 2);
        QCOMPARE(handoff->criteria.last().text, "Check headings");
        QCOMPARE(draft.notes.sources.first().lines, QList<int>{5});
    }

    void addInstructionToExistingStep() {
        const auto input = decodeWorkflow(example("review.workflow.json"));
        QVERIFY(input.plan);
        duringDialog("workflowPicker", [](QDialog* picker) {
            picker->resize(510, 560);
            auto* tabs = picker->findChild<QTabWidget*>("workflowSourceTabs");
            QTRY_COMPARE(tabs->count(), 2);
            auto* type = picker->findChild<QComboBox*>("workflowSourceType");
            type->setCurrentIndex(type->findData(static_cast<int>(WorkflowSourceKind::Instructions)));
            paste(picker, "# Documents\n- Verify links\n- Check headings\n");
            auto* table = picker->findChild<QTableView*>("workflowSourceItems");
            QTRY_COMPARE(table->model()->rowCount(), 2);
            table->setCurrentIndex(table->model()->index(1, 0));
            QTest::keyClick(table, Qt::Key_Space);
            tabs->setCurrentIndex(1);
            auto* use = picker->findChild<QComboBox*>("workflowUse");
            use->setCurrentIndex(use->findData(WorkflowChoice::Criterion));
            auto* destination = picker->findChild<QComboBox*>("workflowDestination");
            destination->setCurrentText("review");
            auto* confirm = picker->findChild<QCheckBox*>("workflowReviewChanges");
            QVERIFY(confirm->isVisible());
            confirm->click();
            QVERIFY(picker->width() <= 510);
            snapshot(picker, "narrow-picker");
            auto* next = button(picker, "workflowContinue");
            QVERIFY(next->isEnabled());
            next->click();
            QTRY_VERIFY(!picker->isVisible());
            duringDialog("workflowEditor", [](QDialog* editor) {
                review(editor);
                accept(editor);
            });
        });
        std::optional<WorkflowDefinition> original = input.plan;
        const auto merged = editWorkflow(nullptr, {}, *input.plan, true, nullptr, &original);
        QVERIFY(merged);
        QVERIFY(!original);
        QCOMPARE(merged->id, input.plan->id);
        QCOMPARE(merged->steps.first().handoff()->criteria.size(), 2);
        QCOMPARE(merged->steps.first().handoff()->criteria.last().text, "Check headings");
        QCOMPARE(input.plan->steps.first().handoff()->criteria.size(), 1);
    }

    void orderedPairsAndReadOnlyRoles() {
        auto input = decodeWorkflow(example("refund.workflow.yaml"));
        QVERIFY(input.plan);
        input.plan->steps[0].goal = QStringLiteral("Keep\u00a0spaces");
        duringDialog("workflowEditor", [](QDialog* editor) {
            auto* role = editor->findChild<QComboBox*>("workflowRole");
            role->setCurrentIndex(role->findData(static_cast<int>(PartRole::Review)));
            editor->findChild<QPlainTextEdit*>("workflowScope")->setPlainText("src/\n!src/keep.py");
            auto* list = editor->findChild<QListWidget*>("workflowSteps");
            list->setCurrentRow(3);
            auto* order = editor->findChild<QPlainTextEdit*>("workflowOrder");
            order->setPlainText("test_order.py::test_a\ntest_order.py::test_a\ntest_order.py::test_b");
            editor->findChild<QSpinBox*>("workflowTarget")->setValue(3);
            review(editor);
            accept(editor);
        });
        const auto edited = editWorkflow(nullptr, {}, *input.plan, false);
        QVERIFY(edited);
        QCOMPARE(edited->steps.at(0).goal, input.plan->steps[0].goal);
        QCOMPARE(edited->steps.at(0).handoff()->role, PartRole::Review);
        QCOMPARE(edited->steps.at(0).handoff()->scope, QStringList({"src/", "!src/keep.py"}));
        const auto& order = edited->steps.at(3).check()->order;
        QCOMPARE(order.target, 2);
        QCOMPARE(order.nodes.size(), 3);
        QCOMPARE(order.nodes[0], order.nodes[1]);
    }

    void rejectChangedSource() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("sample.json");
        const auto bytes = example("review.workflow.json");
        QVERIFY(save(path, bytes));
        duringDialog("workflowPicker", [path, bytes](QDialog* picker) {
            QTimer::singleShot(0, qApp, [path] {
                auto* file = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                QVERIFY(file);
                QVERIFY2(chooseDialogFile(file, path), qPrintable(path));
            });
            button(picker, "workflowOpen")->click();
            const auto* items = picker->findChild<QTableView*>("workflowSourceItems");
            QTRY_COMPARE(items->model()->rowCount(), 2);
            continueImport(picker);
            duringDialog("workflowEditor", [path, bytes](QDialog* editor) {
                review(editor);
                QVERIFY(save(path, bytes + " "));
                auto* buttonConfirm = button(editor, "workflowConfirm");
                buttonConfirm->click();
                auto* json = editor->findChild<QPlainTextEdit*>("workflowJson");
                QTRY_VERIFY(json->toPlainText().isEmpty());
                QVERIFY(!buttonConfirm->isEnabled());
                QVERIFY(editor->isVisible());
            });
        });
        QVERIFY(!editWorkflow(nullptr, dir.path(), {}, true));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files), QStringList{"sample.json"});
    }

    void narrowAndLocalized_data() {
        QTest::addColumn<QString>("locale");
        for (const auto& language : builtInLanguages()) QTest::newRow(qPrintable(language.locale)) << language.locale;
    }

    void boundedPreviewAndCancel() {
        constexpr int kSamples = 21;
        constexpr int kSources = WorkflowLimits::kTotalBytes / WorkflowLimits::kBytes;
        constexpr int kPerFile = WorkflowLimits::kSteps / kSources;
        QByteArray bytes;
        for (int i = 0; i < kPerFile; ++i) bytes += "- [ ] Step " + QByteArray::number(i) + "\n";
        bytes += "~~~\n";
        bytes += QByteArray(WorkflowLimits::kBytes - bytes.size(), 'x');
        WorkflowSelections picks;
        picks.reviewed = true;
        for (int i = 0; i < kSources; ++i) {
            for (int j = 0; j < kPerFile; ++j) picks.choices.append(WorkflowChoice{i, j});
        }
        QList<qint64> preview, filtering, cancellation;
        for (int sample = 0; sample < kSamples; ++sample) {
            QElapsedTimer timer;
            timer.start();
            QList<WorkflowSource> files;
            for (int i = 0; i < kSources; ++i) files.append(inspectWorkflowSource(bytes, WorkflowSourceKind::Markdown));
            const auto draft = composeWorkflow({"measure", "Measure", {}, {}}, files, picks);
            QVERIFY2(draft.error.isEmpty(), qPrintable(draft.error));
            QCOMPARE(draft.plan.steps.size(), WorkflowLimits::kSteps);
            const auto result = previewWorkflow(draft.plan, {}, files);
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
            preview.append(timer.nsecsElapsed());
            workflowUi::Rows rows;
            rows.append(files);
            workflowUi::Filter filter(&rows);
            timer.restart();
            for (int i = 0; i < kSources; ++i) {
                rows.activate(i);
                filter.show({}, workflowUi::Rows::All, "step");
                QCOMPARE(filter.rowCount(), kPerFile);
            }
            filtering.append(timer.nsecsElapsed());
            duringDialog("workflowEditor", [&timer](QDialog* editor) {
                timer.restart();
                editor->reject();
            });
            QVERIFY(!editWorkflow(nullptr, {}, draft.plan, false));
            cancellation.append(timer.nsecsElapsed());
        }
        const auto report = [](const char* name, QList<qint64>& samples) {
            std::sort(samples.begin(), samples.end());
            qInfo() << "64 steps / 1 MiB" << name << "median and P95 in microseconds"
                    << samples.at(kSamples / 2) / 1000 << samples.at(kSamples * 95 / 100) / 1000;
        };
        report("preview", preview);
        report("filter", filtering);
        report("cancel", cancellation);
    }

    void narrowAndLocalized() {
        QFETCH(QString, locale);
        JsonTranslator translator;
        if (locale != "en") {
            QVERIFY(translator.loadFile(":/i18n/" + locale + ".json"));
            QVERIFY(qApp->installTranslator(&translator));
        }
        const auto cleanup = qScopeGuard([&] { qApp->removeTranslator(&translator); });
        const auto initial = decodeWorkflow(example("refund.workflow.yaml"));
        QVERIFY(initial.plan);
        duringDialog("workflowEditor", [locale](QDialog* editor) {
            auto* tabs = editor->findChild<QTabWidget*>("workflowEditorTabs");
            auto* list = editor->findChild<QListWidget*>("workflowSteps");
            if (locale != "en") QVERIFY(editor->windowTitle() != "Workflow editor");
            editor->resize(1000, 700);
            QTRY_COMPARE(tabs->count(), 3);
            snapshot(editor, "editor-" + locale);
            list->setCurrentRow(3);
            QCOMPARE(editor->findChild<QSpinBox*>("workflowTarget")->value(), 2);
            editor->resize(510, 510);
            QTRY_COMPARE(tabs->count(), 4);
            QVERIFY(editor->width() <= 510);
            QCOMPARE(list->currentRow(), 3);
            tabs->setCurrentIndex(1);
            snapshot(editor, "narrow-" + locale);
            editor->resize(1000, 700);
            QTRY_COMPARE(tabs->count(), 3);
            QCOMPARE(list->currentRow(), 3);
            review(editor);
            accept(editor);
        });
        const auto result = editWorkflow(nullptr, {}, *initial.plan, false);
        QVERIFY(result);
        QCOMPARE(workflowDigest(*result), workflowDigest(*initial.plan));
    }
};

QTEST_MAIN(TestWorkflowEditor)
#include "test_workflow_editor.moc"
