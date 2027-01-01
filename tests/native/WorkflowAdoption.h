#pragma once

#include "core/IntegrationDraft.h"
#include "ui/CodeEditor.h"

#include <QtTest>

namespace workflow_fixture {

inline QList<je::IntegrationSelection> selections(const je::WorktreeComparison& pair) {
    const auto analysis = je::analyzeOverlaps(pair, {}, true);
    QList<je::IntegrationSelection> selected;
    for (qsizetype row = 0; row < analysis.size(); ++row) {
        for (const auto& part : analysis.at(row).segments) {
            if (part.left.text != part.base.text) selected.append({row, false, part});
            if (part.right.text != part.base.text) selected.append({row, true, part});
        }
    }
    return selected;
}

inline void applyAndUndo(const je::AdoptionFile& file, bool keepLocalCase) {
    je::CodeEditor editor;
    QString error;
    QVERIFY2(editor.loadFile(file.path, &error), qPrintable(error));
    if (keepLocalCase) {
        auto cursor = editor.document()->find("def test_currency");
        QVERIFY(!cursor.isNull());
        cursor.setPosition(cursor.selectionStart());
        cursor.insertText("def test_local():\n    assert refund_currency('local') == 'TWD'\n\n\n");
    }
    const auto original = editor.currentText();
    const auto plan = je::planAdoption(file.inputs, original);
    QVERIFY2(!plan.edits.isEmpty(), qPrintable(plan.error));
    QVERIFY(editor.applyAdoption(file, editor.textRevision(), plan.edits));
    QCOMPARE(editor.currentText(), plan.preview);
    editor.undo();
    QCOMPARE(editor.currentText(), original);
    editor.redo();
    QCOMPARE(editor.currentText(), plan.preview);
    if (keepLocalCase) QVERIFY(editor.currentText().contains("def test_local"));
    QVERIFY2(editor.save(&error), qPrintable(error));
}

inline void adoptBoth(const QString& root, const QString& store, je::IntegrationReport* report = nullptr) {
    const auto pair = je::compareWorktrees(root + "/cache", root + "/regression", store, {});
    QVERIFY2(pair.error.isEmpty(), qPrintable(pair.error));
    QCOMPARE(pair.rows.size(), 2);
    const auto selected = selections(pair);
    je::IntegrationReport previous;
    for (const auto& path : {QStringLiteral("billing.py"), QStringLiteral("test_order.py")}) {
        const auto check = je::checkIntegration(pair, selected, root + "/integration", store, previous, {});
        QVERIFY2(check.error.isEmpty(), qPrintable(check.error));
        QList<je::ChangeRef> refs;
        for (const auto& item : check.report.items) {
            if (item.path == path) refs.append(je::changeRef(check.report, item));
        }
        QVERIFY(!refs.isEmpty());
        const auto file = je::readAdoptionFile(pair, check, selected, refs, {});
        QVERIFY2(file.error.isEmpty(), qPrintable(file.error));
        applyAndUndo(file, !report && path == "test_order.py");
        if (QTest::currentTestFailed()) return;
        previous = check.report;
    }
    const auto saved = je::checkIntegration(pair, selected, root + "/integration", store, previous, {});
    QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
    if (report) *report = saved.report;
    QCOMPARE(saved.report.items.size(), selected.size());
    for (const auto& item : saved.report.items) QCOMPARE(item.status, je::IntegrationStatus::Same);
}

}  // namespace workflow_fixture
