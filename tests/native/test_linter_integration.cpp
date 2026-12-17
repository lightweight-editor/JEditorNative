#include "core/LanguageServers.h"
#include "core/BackgroundTasks.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LinterLsp.h"
#include "ui/LspManager.h"
#include "ui/RefactorIntegration.h"

#include <QDialog>
#include <QFile>
#include <QMenu>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& text) {
    QFile file(dir.filePath(name));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(text);
    }
    return dir.filePath(name);
}

bool hasCode(const QList<je::Diagnostic>& diagnostics, const QString& code) {
    return std::any_of(diagnostics.cbegin(), diagnostics.cend(), [&code](const je::Diagnostic& d) { return d.code == code; });
}

}  // namespace

class TestLinterIntegration : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        if (je::findProgram("ruff", {}).isEmpty()) {
            QSKIP("ruff is not on PATH");
        }
    }

    void ruffDiagnosticsAndFixesJoinThePrimaryServers() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "a.py", "import os\nimport sys\n\nprint(sys.argv)\n");
        je::LspManager manager;
        manager.setProjectRoot(dir.path());
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        je::EditorLsp lsp(&editor, &manager);
        // ruff 的 F401（沒用到的 import）和主要伺服器的診斷合在一起 / ruff's F401 joins the primary server's diagnostics.
        QTRY_VERIFY_WITH_TIMEOUT(hasCode(manager.diagnostics(path), "F401"), kTimeoutMs);
        auto* linter = editor.findChild<je::LinterLsp*>(QString(), Qt::FindDirectChildrenOnly);
        QVERIFY(linter != nullptr && linter->isReady());
        QList<je::CodeActionEntry> actions;
        bool answered = false;
        linter->requestCodeActions({{0, 0}, {0, 9}}, QJsonArray(), [&](const QList<je::CodeActionEntry>& found) {
            actions = found;
            answered = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(answered, kTimeoutMs);
        QVERIFY(!actions.isEmpty());
    }

    void cancellingOptimizationOrRetargetingTheEditorDiscardsItsResult_data() {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("renamed") << false;
        QTest::newRow("cancelled") << true;
    }

    void cancellingOptimizationOrRetargetingTheEditorDiscardsItsResult() {
        QFETCH(bool, cancel);
        QTemporaryDir dir;
        const auto path = writeFile(dir, "app.py", "import os\nprint('hello')\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QWidget window;
        je::RefactorIntegration::Hooks hooks;
        hooks.projectRoot = [&dir] { return dir.path(); };
        hooks.lspFor = [](auto*) { return nullptr; };
        je::RefactorIntegration refactor(&window, hooks);
        bool continued = false;
        refactor.optimizeImports(&editor, [&] { continued = true; });
        auto& tasks = je::BackgroundTasks::instance();
        QVERIFY(!tasks.active().isEmpty());
        if (cancel) {
            tasks.cancel(tasks.active().last().id);
        } else {
            editor.setFilePath(dir.filePath("renamed.py"));
        }
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        QCOMPARE(editor.currentText(), QString("import os\nprint('hello')\n"));
        QVERIFY(!continued);
    }

    void formatSelectionLeavesOtherLinesUntouchedAndUndoable() {
        QTemporaryDir dir;
        const QByteArray original = "value= 1\nother= 2\n";
        const auto path = writeFile(dir, "format.py", original);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        auto cursor = editor.textCursor();
        cursor.setPosition(0);
        cursor.setPosition(8, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        QWidget window;
        je::RefactorIntegration::Hooks hooks;
        hooks.projectRoot = [&dir] { return dir.path(); };
        hooks.currentEditor = [&] { return &editor; };
        hooks.lspFor = [](auto*) { return nullptr; };
        je::RefactorIntegration integration(&window, hooks);
        QMenu menu;
        integration.addCodeActions(&menu);
        for (auto* action : menu.actions()) {
            if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_L)) {
                action->trigger();
                break;
            }
        }
        auto* dialog = window.findChild<QDialog*>();
        QVERIFY(dialog);
        dialog->accept();
        QVERIFY(!je::BackgroundTasks::instance().active().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), QString("value = 1\nother= 2\n"), kTimeoutMs);
        editor.undo();
        QCOMPARE(editor.currentText(), QString::fromUtf8(original));
    }

    void optimizeImportsSortsAndRemovesUnusedOnes() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "b.py", "import sys\nimport os\nimport json\n\nprint(sys.argv, json.dumps(1))\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QWidget window;
        je::RefactorIntegration::Hooks hooks;
        hooks.projectRoot = [&dir] { return dir.path(); };
        hooks.lspFor = [](je::CodeEditor*) { return nullptr; };
        je::RefactorIntegration refactor(&window, hooks);
        refactor.optimizeImports(&editor);
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), QString("import json\nimport sys\n\nprint(sys.argv, json.dumps(1))\n"),
                                  kTimeoutMs);
        // 一次編輯就能復原 / One edit, undone in one step.
        editor.undo();
        QCOMPARE(editor.currentText(), QString("import sys\nimport os\nimport json\n\nprint(sys.argv, json.dumps(1))\n"));
    }
};

QTEST_MAIN(TestLinterIntegration)
#include "test_linter_integration.moc"
