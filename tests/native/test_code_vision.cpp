#include "core/FileIndex.h"
#include "core/LspClient.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/CodeVisionLayout.h"
#include "ui/CodeVision.h"
#include "ui/EditorAssist.h"
#include "ui/EditorDecorations.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/UsagePanel.h"

#include <QFile>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTreeWidget>
#include <QtTest>

namespace {

void activateLink(je::CodeEditor* editor, const QRect& rect) {
    const auto center = rect.center();
    QMouseEvent press(QEvent::MouseButtonPress, center, center, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, center, center, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(editor->viewport(), &press);
    QCoreApplication::sendEvent(editor->viewport(), &release);
}

void checkCursor(je::CodeEditor* editor, int line) {
    const auto block = editor->document()->findBlockByNumber(line);
    const auto rect = editor->cursorRect(QTextCursor(block));
    QCOMPARE(editor->cursorForPosition(rect.center()).blockNumber(), line);
}

}  // namespace

class TestCodeVision : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
    }

    void headersReserveSpaceWithoutChangingTextOrUndo() {
        je::CodeEditor editor;
        auto* layout = dynamic_cast<je::CodeVisionLayout*>(editor.document()->documentLayout());
        QVERIFY(layout);
        editor.setPlainText("first\ndef greet():\n    pass\n");
        editor.resize(500, 300);
        editor.show();
        const auto source = editor.currentText();
        const auto revision = editor.textRevision();
        const auto definition = QTextCursor(editor.document()->findBlockByNumber(1));
        const int y = editor.cursorRect(definition).top();
        const int gap = editor.fontMetrics().height();
        layout->setHeaders({1}, gap);
        QCOMPARE(editor.cursorRect(definition).top(), y + gap);
        auto* split = new je::CodeEditor(&editor, nullptr);
        split->resize(500, 300);
        split->show();
        QCOMPARE(split->cursorRect(definition).top(), y + gap);
        checkCursor(&editor, 1);
        checkCursor(split, 1);
        checkCursor(split, 2);
        layout->setHeaders({}, 0);
        QCOMPARE(editor.cursorRect(definition).top(), y);
        QCOMPARE(editor.currentText(), source);
        QCOMPARE(editor.textRevision(), revision);
        QVERIFY(!editor.document()->isUndoAvailable());
        QVERIFY(!editor.document()->isModified());
    }

    void scrollingKeepsEachCaretAndTheLastLineReachable() {
        je::CodeEditor editor;
        auto* layout = dynamic_cast<je::CodeVisionLayout*>(editor.document()->documentLayout());
        QVERIFY(layout);
        editor.resize(500, 260);
        editor.setPlainText(QString("def f():\n    pass\n").repeated(100));
        editor.show();
        QSet<int> headers;
        for (int i = 0; i < editor.blockCount(); i += 2) {
            headers.insert(i);
        }
        layout->setHeaders(headers, editor.fontMetrics().height());
        auto* scroll = editor.verticalScrollBar();
        scroll->setValue(64);
        for (int line = 64; line <= 68; ++line) {
            checkCursor(&editor, line);
        }
        editor.goTo({editor.blockCount() - 1, 0});
        QCoreApplication::processEvents();
        QVERIFY(editor.viewport()->rect().contains(editor.cursorRect().center()));
        layout->setHeaders({}, 0);
        editor.goTo({0, 0});
        checkCursor(&editor, 0);
        checkCursor(&editor, 1);
    }

    void usageCountsComeFromTheRealServer() {
        const QString ty = qEnvironmentVariable("JEDITOR_TEST_TY");
        if (ty.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_TY to run the live Code Vision test");
        }
        auto preferences = je::openSettings();
        preferences->setValue(QLatin1StringView(je::settings_keys::kServerPrefix) + QStringLiteral("python"),
                              QStringLiteral("\"%1\" server").arg(ty));
        preferences->setValue(QLatin1StringView(je::settings_keys::kLinterPrefix) + QStringLiteral("python"),
                              QLatin1StringView(je::settings_keys::kLinterDisabled));
        preferences->setValue("editor/codeVision", true);
        QTemporaryDir project;
        QFile file(project.filePath("main.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("def greet(name):\n    return name\n\ngreet('a')\ngreet('b')\n");
        file.close();
        je::LspManager manager;
        manager.setProjectRoot(project.path());
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.resize(600, 280);
        QVERIFY(editor.loadFile(file.fileName(), nullptr));
        auto* lsp = new je::EditorLsp(&editor, &manager);
        settings.attach(&editor, lsp);
        editor.show();
        QTRY_VERIFY_WITH_TIMEOUT(lsp->supports("referencesProvider"), 15000);
        const auto generation = lsp->sessionGeneration();
        QVERIFY(generation > 0);
        bool cancelled = false;
        const int ticket = lsp->requestUsageCount(4, &editor, [&cancelled](std::optional<int>) { cancelled = true; });
        QVERIFY(ticket >= 0);
        lsp->cancelUsageCount(ticket, generation);
        int received = -1;
        auto count = [&received](std::optional<int> n) { received = n.value_or(-2); };
        QVERIFY(lsp->requestUsageCount(4, &editor, count) >= 0);
        QTRY_COMPARE_WITH_TIMEOUT(received, 2, 5000);
        QVERIFY(!cancelled);
        manager.restartAll();
        auto* replacement = manager.clientFor("python");
        QVERIFY(replacement);
        QTRY_VERIFY_WITH_TIMEOUT(lsp->supports("referencesProvider"), 15000);
        QVERIFY(lsp->sessionGeneration() > generation);
        received = -1;
        const int next = lsp->requestUsageCount(4, &editor, count);
        lsp->cancelUsageCount(next, generation);
        QTRY_COMPARE_WITH_TIMEOUT(received, 2, 5000);
        verifyLinks(&editor, &settings);
        QSignalSpy stopped(replacement, &je::LspClient::stopped);
        replacement->stop();
        QTRY_COMPARE_WITH_TIMEOUT(stopped.count(), 1, 5000);
    }

    void hiddenEditorsDoNotComputeMethodSeparators() {
        je::EditorDecorations settings({});
        auto options = settings.options();
        options.methodSeparators = true;
        options.spelling = false;
        options.injections = false;
        settings.setOptions(options);
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("@decorate\ndef f():\n    pass\nclass C:\n    def method(self): pass");
        auto* decor = settings.attach(&editor, nullptr);
        QVERIFY(decor->separatorLines().isEmpty());
        editor.show();
        QTRY_COMPARE(decor->separatorLines(), QList<int>({0, 3, 4}));
        editor.hide();
        QVERIFY(decor->separatorLines().isEmpty());
    }

private:
    void verifyUsages(je::CodeEditor* editor, je::EditorDecorations* settings, const QRect& rect) {
        je::FileIndex index;
        index.rebuild(QFileInfo(editor->filePath()).absolutePath());
        je::UsagePanel panel(&index, [editor] { return QList<je::CodeEditor*>{editor}; }, nullptr);
        QSignalSpy ready(&panel, &je::UsagePanel::resultsReady);
        connect(settings, &je::EditorDecorations::findUsagesRequested, &panel, [&panel](je::CodeEditor* view) {
            panel.findReferences(view, view->findChild<je::EditorLsp*>());
        });
        activateLink(editor, rect);
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 5000);
        auto* tree = panel.findChild<QTreeWidget*>();
        QVERIFY(tree && tree->topLevelItemCount() == 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
        panel.find(editor, editor->findChild<je::EditorLsp*>(), false);
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 2, 5000);
        QCOMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 3);
    }

    void verifyLinks(je::CodeEditor* editor, je::EditorDecorations* settings) {
        QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<je::CodeVision*>(), 3000);
        auto* vision = editor->findChild<je::CodeVision*>();
        QTRY_COMPARE_WITH_TIMEOUT(vision->count(0).value_or(-1), 2, 5000);
        const auto rect = vision->linkRect(editor, 0);
        QVERIFY(!rect.isEmpty());
        QVERIFY(rect.bottom() < editor->cursorRect(QTextCursor(editor->document()->firstBlock())).top());
        QSignalSpy usages(settings, &je::EditorDecorations::findUsagesRequested);
        verifyUsages(editor, settings, rect);
        QCOMPARE(usages.count(), 1);
        QCOMPARE(editor->textCursor().position(), 4);
        QMenu menu;
        je::EditorAssist::forView(editor)->addActions(menu, editor, 4);
        QVERIFY(!menu.actions().isEmpty());
        QVERIFY(menu.actions().constFirst()->text().contains("2"));
        menu.actions().constFirst()->trigger();
        QCOMPARE(usages.count(), 2);
        auto* other = new je::CodeEditor(editor, nullptr);
        settings->attach(other, nullptr);
        other->show();
        QTRY_VERIFY(!vision->linkRect(other, 0).isEmpty());
        activateLink(other, vision->linkRect(other, 0));
        QCOMPARE(usages.count(), 3);
        QCOMPARE(usages.last().first().value<je::CodeEditor*>(), other);
        editor->hide();
        other->appendPlainText("greet('third')");
        QVERIFY(!vision->count(0));
        menu.actions().constFirst()->trigger();
        QCOMPARE(usages.count(), 3);
        QTRY_COMPARE_WITH_TIMEOUT(vision->count(0).value_or(-1), 3, 5000);
        auto options = settings->options();
        options.codeVision = false;
        settings->setOptions(options);
        QVERIFY(!vision->count(0));
        QVERIFY(vision->linkRect(other, 0).isEmpty());
        other->cursorRect(QTextCursor(other->document()->firstBlock()));
        QCOMPARE(other->document()->firstBlock().layout()->lineAt(0).position().y(), 0);
    }

    QTemporaryDir settings_;
};

QTEST_MAIN(TestCodeVision)
#include "test_code_vision.moc"
