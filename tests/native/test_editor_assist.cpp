#include "ui/CodeEditor.h"
#include "ui/EditorAssist.h"
#include "ui/EditorDecorations.h"

#include <QMenu>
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
