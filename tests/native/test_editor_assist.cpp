#include "ui/CodeEditor.h"
#include "ui/EditorAssist.h"
#include "ui/EditorDecorations.h"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QtTest>

namespace {

QStringList spellingMarks(je::CodeEditor* view) {
    QStringList words;
    for (const auto& selection : view->extraSelections()) {
        if (selection.format.underlineStyle() == QTextCharFormat::SpellCheckUnderline) {
            words.append(selection.cursor.selectedText());
        }
    }
    return words;
}

QAction* findAction(const QMenu& menu, const QString& text) {
    for (auto* action : menu.actions()) {
        if (action->text().contains(text)) {
            return action;
        }
    }
    return nullptr;
}

bool hasToken(je::CodeEditor* view, const QString& expected) {
    for (const auto& selection : view->extraSelections()) {
        if (selection.cursor.selectedText() == expected && selection.format.hasProperty(QTextFormat::ForegroundBrush)) {
            return true;
        }
    }
    return false;
}

}  // namespace

class TestEditorAssist : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
    }

    void init() {
        je::EditorDecorations settings({});
        settings.setOptions({});
    }

    void activeViewsTrackTextAndShareUnderlines() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("recieve = 0 # teh");
        settings.attach(&editor, nullptr);
        editor.show();
        QTRY_COMPARE_WITH_TIMEOUT(spellingMarks(&editor), QStringList{"teh"}, 1200);
        const int before = editor.textRevision();
        auto* other = new je::CodeEditor(&editor, nullptr);
        settings.attach(other, nullptr);
        other->show();
        QTRY_COMPARE(spellingMarks(other), QStringList{"teh"});
        QCOMPARE(editor.textRevision(), before);
        editor.hide();
        other->setPlainText("# recieve");
        QTRY_COMPARE(spellingMarks(other), QStringList{"recieve"});
        QVERIFY(spellingMarks(&editor).isEmpty());
        editor.show();
        QTRY_COMPARE(spellingMarks(&editor), QStringList{"recieve"});
    }

    void correctionsAreUndoableAndStaleMenusAreSafe() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("# Teh title\nrecieve");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QVERIFY(assist);
        QString status;
        assist->nextTypo(&editor, [&status](const QString& text) { status = text; });
        QTRY_COMPARE(editor.textCursor().selectedText(), "Teh");
        QVERIFY(status.contains("Alt+Enter"));
        QMenu menu;
        assist->addActions(menu, &editor, 3);
        QVERIFY(menu.actions().constFirst()->text().contains("The"));
        menu.actions().constFirst()->trigger();
        QCOMPARE(editor.currentText(), "# The title\nrecieve");
        editor.undo();
        QCOMPARE(editor.currentText(), "# Teh title\nrecieve");
        menu.actions().constFirst()->trigger();
        QCOMPARE(editor.currentText(), "# Teh title\nrecieve");
        editor.setPlainText("# Replaced");
        menu.actions().constFirst()->trigger();
        QCOMPARE(editor.currentText(), "# Replaced");
    }

    void ignoreFileAndAcceptAcrossFiles() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("teh TEH recieve");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QTRY_COMPARE(spellingMarks(&editor).size(), 3);
        QMenu menu;
        assist->addActions(menu, &editor, 0);
        auto* ignore = menu.actions().value(1);
        QVERIFY(ignore && ignore->text().contains("Ignore"));
        ignore->trigger();
        QTRY_COMPARE(spellingMarks(&editor), QStringList{"recieve"});
        QMenu second;
        assist->addActions(second, &editor, 8);
        auto* accept = second.actions().value(2);
        QVERIFY(accept && accept->text().contains("dictionary"));
        accept->trigger();
        QVERIFY(settings.options().acceptedWords.contains("recieve"));
        je::EditorDecorations reopened({});
        QCOMPARE(reopened.options().acceptedWords, QStringList{"recieve"});
        je::CodeEditor other;
        other.setLanguage("markdown");
        other.setPlainText(editor.currentText());
        reopened.attach(&other, nullptr);
        other.show();
        QTRY_COMPARE(spellingMarks(&other), QStringList({"teh", "TEH"}));
        QVERIFY(spellingMarks(&editor).isEmpty());
    }

    void syntaxAndFragmentEditsRespectTheHostString() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("python");
        const QString original = "query = 'select 42'\nvalue = json.loads(\"{\\\"count\\\":1}\")";
        editor.setPlainText(original);
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QVERIFY(assist->requestNow());
        QTRY_VERIFY_WITH_TIMEOUT(hasToken(&editor, "select"), 1000);
        QMenu menu;
        assist->addActions(menu, &editor, static_cast<int>(original.indexOf("count")));
        auto* edit = findAction(menu, "JSON");
        QVERIFY(edit);
        edit->trigger();
        auto* dialog = editor.findChild<QDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        auto* fragment = dialog->findChild<QPlainTextEdit*>();
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(fragment && buttons);
        auto* apply = buttons->button(QDialogButtonBox::Ok);
        QCOMPARE(fragment->toPlainText(), "{\"count\":1}");
        fragment->setPlainText("{\"count\":}");
        QTRY_VERIFY(dialog->findChild<QLabel*>("fragmentStatus")->text().contains("Invalid JSON"));
        QVERIFY(!apply->isEnabled());
        fragment->setPlainText("{\n  \"count\":2\n}");
        QTRY_VERIFY(apply->isEnabled());
        apply->click();
        QCOMPARE(editor.currentText(), "query = 'select 42'\nvalue = json.loads(\"{\\n  \\\"count\\\":2\\n}\")");
        editor.undo();
        QCOMPARE(editor.currentText(), original);
    }

    void manuallyInjectAndEditAnOrdinaryString() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("pattern = 'old'");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QString message;
        assist->editFragment(&editor, 12, [&message](const QString& text) { message = text; });
        QTRY_VERIFY(editor.findChild<QDialog*>());
        auto* dialog = editor.findChild<QDialog*>();
        auto* languages = dialog->findChild<QComboBox*>();
        QVERIFY(languages);
        languages->setCurrentIndex(languages->findData("regex"));
        QCOMPARE(languages->currentData().toString(), "regex");
        auto* apply = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        dialog->findChild<QPlainTextEdit*>()->setPlainText("[a-z]+\\d");
        QTRY_VERIFY(apply->isEnabled());
        apply->click();
        QCOMPARE(editor.currentText(), "pattern = '[a-z]+\\\\d'");
        QVERIFY(message.isEmpty());
    }

    void aSplitEditInvalidatesAnOpenFragmentDialog() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("~~~sql\nselect 1;\n~~~");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* other = new je::CodeEditor(&editor, nullptr);
        settings.attach(other, nullptr);
        other->show();
        QTRY_VERIFY_WITH_TIMEOUT(hasToken(other, "select"), 1200);
        auto* assist = je::EditorAssist::forView(other);
        QMenu menu;
        assist->addActions(menu, other, 8);
        auto* edit = findAction(menu, "SQL");
        QVERIFY(edit);
        edit->trigger();
        auto* dialog = other->findChild<QDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        auto* apply = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        dialog->findChild<QPlainTextEdit*>()->setPlainText("select 2;");
        QTRY_VERIFY(apply->isEnabled());
        editor.setPlainText("Newer text");
        QVERIFY(!apply->isEnabled());
        apply->click();
        QCOMPARE(editor.currentText(), "Newer text");
        dialog->close();
    }

    void hidingCancelsThePendingFragmentAction() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("~~~sql\nselect 42;\n~~~");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QSignalSpy updates(assist, &je::EditorAssist::updated);
        assist->editFragment(&editor, 8, [](const QString&) {});
        editor.hide();
        editor.show();
        QTRY_COMPARE(updates.count(), 1);
        QVERIFY(hasToken(&editor, "select"));
        QVERIFY(!editor.findChild<QDialog*>());
    }

    void queuedCommandsRespectTheLatestCaret() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("teh title\nother line");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QString message;
        assist->nextTypo(&editor, [&message](const QString& text) { message = text; });
        editor.goTo({1, 0});
        QTRY_COMPARE(spellingMarks(&editor), QStringList{"teh"});
        QCOMPARE(editor.textCursor().blockNumber(), 1);
        QVERIFY(!editor.textCursor().hasSelection());
        QVERIFY(message.isEmpty());
    }

    void contextMenuMergesStandardActionsAndCorrections() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("teh title");
        settings.attach(&editor, nullptr);
        editor.show();
        QTRY_COMPARE(spellingMarks(&editor), QStringList{"teh"});
        auto* viewport = editor.viewport();
        const QPoint pos = editor.cursorRect().center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, viewport->mapToGlobal(pos));
        QVERIFY(QCoreApplication::sendEvent(viewport, &event));
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QVERIFY(findAction(*menu, "the"));
        QVERIFY(findAction(*menu, "Ignore"));
        QVERIFY(findAction(*menu, "Undo"));
        menu->close();
    }

    void hiddenDisabledAndLargeEditorsStayIdle() {
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("markdown");
        editor.setPlainText("teh");
        settings.attach(&editor, nullptr);
        auto* assist = je::EditorAssist::forView(&editor);
        QSignalSpy updates(assist, &je::EditorAssist::updated);
        QVERIFY(!assist->requestNow());
        editor.show();
        editor.hide();
        QVERIFY(!assist->requestNow());
        auto options = settings.options();
        options.spelling = false;
        options.injections = false;
        settings.setOptions(options);
        editor.show();
        editor.setPlainText("teh teh");
        QVERIFY(!assist->requestNow());
        editor.setPlainText(QString("teh ").repeated(je::AnalysisSnapshot::kMaxChars / 4 + 1));
        options.spelling = true;
        settings.setOptions(options);
        QVERIFY(!assist->requestNow());
        QTest::qWait(500);
        QCOMPARE(updates.count(), 0);
    }

    void queuedWorkCannotPublishAnOlderRevision() {
        auto* pool = QThreadPool::globalInstance();
        const int max = pool->maxThreadCount();
        QSemaphore started, gate;
        pool->setMaxThreadCount(1);
        auto blocker = QtConcurrent::run([&] {
            started.release();
            gate.acquire();
        });
        const auto cleanup = qScopeGuard([&] {
            gate.release();
            blocker.waitForFinished();
            pool->setMaxThreadCount(max);
        });
        QVERIFY(started.tryAcquire(1, 3000));
        je::EditorDecorations settings({});
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("# teh");
        settings.attach(&editor, nullptr);
        editor.show();
        auto* assist = je::EditorAssist::forView(&editor);
        QSignalSpy updates(assist, &je::EditorAssist::updated);
        QVERIFY(assist->requestNow());
        editor.setPlainText("# recieve");
        editor.setPlainText("# occured");
        QCoreApplication::processEvents();
        QCOMPARE(updates.count(), 0);
        gate.release();
        QTRY_COMPARE(spellingMarks(&editor), QStringList{"occured"});
        QCOMPARE(updates.count(), 1);
        QTest::qWait(500);
        QCOMPARE(updates.count(), 1);
    }

private:
    QTemporaryDir settings_;
};

QTEST_MAIN(TestEditorAssist)
#include "test_editor_assist.moc"
