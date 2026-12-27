#include "core/BackgroundTasks.h"
#include "core/IntegrationDraft.h"
#include "core/LargeFile.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxTree.h"
#include "syntax/TreeSitterHighlighter.h"
#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"
#include "ui/EditorLsp.h"
#include "ui/FindBar.h"
#include "ui/FoldingController.h"
#include "ui/LocalHistoryDialog.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QDeadlineTimer>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolButton>
#include <QtTest>

namespace {

// 測試的等待迴圈每輪會睡一下，再加上 AddressSanitizer，幾萬行要上色半分鐘 / The tests' waiting loop sleeps between turns, and with
// AddressSanitizer on top, tens of thousands of lines take half a minute to colour.
constexpr int kColouringTimeoutMs = 90000;

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    const QString path = dir.filePath(name);
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(bytes);
    }
    return path;
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void placeCursor(je::CodeEditor& editor, int position) {
    QTextCursor cursor = editor.textCursor();
    cursor.setPosition(position);
    editor.setTextCursor(cursor);
}

void selectRange(je::CodeEditor& editor, int start, int end) {
    QTextCursor cursor(editor.document());
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
}

QToolButton* findButton(je::FindBar& bar, const QString& name) {
    for (auto* button : bar.findChildren<QToolButton*>()) {
        if (button->text() == name || (button->isCheckable() && button->accessibleName() == name)) {
            return button;
        }
    }
    return nullptr;
}

}  // namespace

class TestCodeEditor : public QObject {
    Q_OBJECT

private slots:
    void adoptingSelectedEditsIsOneUndoAndNeverWrites() {
        QTemporaryDir dir;
        const QByteArray disk = QString::fromUtf8("費用😀\r\nold\r\nsame\r\nlast\r\n").toUtf8();
        je::AdoptionFile file;
        file.path = writeFile(dir, "cases.txt", disk);
        file.digests.back() = QCryptographicHash::hash(disk, QCryptographicHash::Sha256);
        file.encoding = "UTF-8";
        file.separator = "\r\n";
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(file.path, nullptr));
        const QString original = editor.currentText();
        editor.insertPlainText("my case\n");
        const QString before = editor.currentText();
        const int revision = editor.textRevision();
        const int first = static_cast<int>(before.indexOf("old"));
        const int last = static_cast<int>(before.indexOf("last"));
        const QList<je::AdoptionEdit> edits{{first, "old", "new"}, {last, "last", "final"}};
        QVERIFY(!editor.applyAdoption(file, revision, {edits.first(), {last, "stale", "fail"}}));
        QVERIFY(!editor.applyAdoption(file, revision, {edits.first(), {first + 1, "ld", "fail"}}));
        QVERIFY(!editor.applyAdoption(file, revision, {edits.first(), {999, "", "fail"}}));
        QCOMPARE(editor.currentText(), before);
        QVERIFY(editor.applyAdoption(file, revision, edits));
        const QString adopted = QString(before).replace("old", "new").replace("last", "final");
        QCOMPARE(editor.currentText(), adopted);
        QVERIFY(editor.document()->isModified());
        QCOMPARE(editor.lineSeparator(), "\r\n");
        QCOMPARE(readFile(file.path), disk);
        editor.insertPlainText("later");
        QVERIFY(!editor.applyAdoption(file, revision, edits));
        editor.undo();
        QCOMPARE(editor.currentText(), adopted);
        editor.undo();
        QCOMPARE(editor.currentText(), before);
        QVERIFY(!editor.applyAdoption(file, revision, edits));
        editor.undo();
        QCOMPARE(editor.currentText(), original);
        editor.redo();
        editor.redo();
        QCOMPARE(editor.currentText(), adopted);
        QCOMPARE(readFile(file.path), disk);
    }

    void adoptionRequiresAnUnchangedEditablePrimaryDocument() {
        QTemporaryDir dir;
        je::AdoptionFile file;
        file.path = writeFile(dir, "file.txt", "original\n");
        file.digests.back() = QCryptographicHash::hash("original\n", QCryptographicHash::Sha256);
        file.encoding = "UTF-8";
        file.separator = "\n";
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(file.path, nullptr));
        QVERIFY(editor.canAdopt(file));
        je::CodeEditor split(&editor);
        QVERIFY(!split.canAdopt(file));
        editor.setReadOnly(true);
        QVERIFY(!editor.canAdopt(file));
        editor.setReadOnly(false);
        editor.beginOthersChange();
        QVERIFY(!editor.canAdopt(file));
        editor.endOthersChange();
        editor.setLineSeparator("\r\n");
        QVERIFY(!editor.canAdopt(file));
        editor.setLineSeparator("\n");
        file.path = writeFile(dir, "different.txt", "original\n");
        QVERIFY(!editor.canAdopt(file));
        QVERIFY(editor.loadFile(file.path, nullptr));
        QVERIFY(editor.canAdopt(file));
        writeFile(dir, "different.txt", "external edit\n");
        QVERIFY(!editor.canAdopt(file));
    }

    void restoringALargeRevisionIsUndoableAndKeepsTheOriginalDiskVersion() {
        QTemporaryDir dir;
        const auto path = writeFile(dir, "history.txt", "old\r\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        const auto restored = QString("a long recovered line\n").repeated(12000);
        QSignalSpy snapshots(&editor, &je::CodeEditor::diskSnapshot);
        editor.replaceDocumentText(restored);
        QVERIFY(editor.isLoading());
        QCOMPARE(editor.currentText(), QString("old\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(editor.currentText(), restored);
        QVERIFY(editor.document()->isModified());
        QVERIFY(!editor.changedOnDisk());
        QCOMPARE(editor.lineSeparator(), QString("\r\n"));
        QCOMPARE(readFile(path), QByteArray("old\r\n"));
        QCOMPARE(snapshots.count(), 0);
        editor.undo();
        QCOMPARE(editor.currentText(), QString("old\n"));
        QVERIFY(!editor.document()->isModified());
        editor.redo();
        QCOMPARE(editor.currentText(), restored);
        QVERIFY(editor.save(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isSaving(), 10000);
        QCOMPARE(readFile(path), QByteArray("a long recovered line\r\n").repeated(12000));
    }

    void oversizedHistoryCannotReplaceTextWithAPartialPage() {
        QTemporaryDir dir;
        const auto path = writeFile(dir, "history.txt", "old\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QSignalSpy error(&editor, &je::CodeEditor::fileError);
        editor.replaceDocumentText(QString("x\n").repeated(150000));
        QTRY_COMPARE_WITH_TIMEOUT(error.count(), 1, 10000);
        QVERIFY(!editor.isReadOnly());
        QVERIFY(!editor.document()->isModified());
        QCOMPARE(editor.currentText(), QString("old\n"));
        QCOMPARE(readFile(path), QByteArray("old\n"));
    }

    void reloadAfterExternalGrowthKeepsThePreviousRevisionUntilTheWorkerFinishes() {
        QTemporaryDir dir;
        const auto path = writeFile(dir, "grown.py", "x = 1\ny = 2\n");
        je::CodeEditor primary;
        QVERIFY(primary.loadFile(path, nullptr));
        auto* split = new je::CodeEditor(&primary);
        primary.goTo({1, 3});
        split->goTo({0, 1});
        const auto bytes = QByteArray("value = 12345\n").repeated(10500);
        writeFile(dir, "grown.py", bytes);
        QVERIFY(primary.reloadFromDisk(nullptr));
        QVERIFY(primary.isLoading());
        QVERIFY(split->isReadOnly());
        QCOMPARE(primary.currentText(), QString("x = 1\ny = 2\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!primary.isLoading(), 10000);
        QCOMPARE(primary.currentText().toUtf8(), bytes);
        QCOMPARE(primary.textCursor().blockNumber(), 1);
        QCOMPARE(split->textCursor().positionInBlock(), 1);
        QVERIFY(primary.syntaxTree() && !primary.isLargeFile());
        QVERIFY(!primary.document()->isModified());
        split->undo();
        QCOMPARE(primary.currentText(), QString("x = 1\ny = 2\n"));
        QVERIFY(primary.document()->isModified());
    }

    void cancellingAReadLeavesThePreviousTextAvailable() {
        QTemporaryDir dir;
        auto& tasks = je::BackgroundTasks::instance();
        QTRY_VERIFY(tasks.active().isEmpty());
        const auto path = writeFile(dir, "initial.txt", "earlier\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        editor.insertPlainText("draft ");
        writeFile(dir, "initial.txt", QByteArray("new content\n").repeated(15000));
        QVERIFY(editor.reloadFromDisk(nullptr));
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QTRY_VERIFY(tasks.active().isEmpty());
        QCOMPARE(editor.currentText(), QString("draft earlier\n"));
        QVERIFY(editor.document()->isModified());
        QVERIFY(!editor.isReadOnly());
        QVERIFY(editor.changedOnDisk());
        QVERIFY(editor.reloadFromDisk(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(editor.currentText().toUtf8(), readFile(path));
    }

    void savingAnInitiallySmallBufferUsesTheLargeFilePathAfterGrowth() {
        QTemporaryDir dir;
        const auto path = writeFile(dir, "saved.txt", "small\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        const auto text = QString("more text\n").repeated(15000);
        editor.insertPlainText(text);
        QVERIFY(editor.save(nullptr));
        QVERIFY(editor.isSaving());
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isSaving(), 10000);
        QVERIFY(!editor.document()->isModified());
        QCOMPARE(readFile(path), text.toUtf8() + "small\n");
    }

    void largeFileUsesEditorConfigBeforeItsFirstDecode() {
        QTemporaryDir dir;
        writeFile(dir, ".editorconfig", "root = true\n[*.txt]\ncharset = latin1\nend_of_line = crlf\nindent_size = 7\n");
        // 同一串位元組也能以 UTF-8 解碼，須由規則決定正確的字元數。
        // These bytes are valid UTF-8 too. Only the project rule tells us how many characters to expect.
        const auto bytes = QByteArray("item \xc3\xa9\n").repeated(18000);
        const auto path = writeFile(dir, "latin.txt", bytes);
        je::CodeEditor editor;
        QSignalSpy loaded(&editor, &je::CodeEditor::fileLoaded);
        QVERIFY(editor.loadFile(path, nullptr));
        QVERIFY(editor.isLoading());
        QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 1, 10000);
        QCOMPARE(editor.encodingName(), QString("ISO-8859-1"));
        QCOMPARE(editor.indentWidth(), 7);
        QCOMPARE(editor.lineSeparator(), QString("\r\n"));
        QCOMPARE(editor.currentText(), QString::fromLatin1(bytes));
        QVERIFY(!editor.document()->isModified());
        QVERIFY(editor.reloadWithEncoding("UTF-8", nullptr));
        QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 2, 10000);
        QCOMPARE(editor.currentText(), QString::fromUtf8(bytes));
        QCOMPARE(editor.lineSeparator(), QString("\r\n"));
    }

    void openingLargeSourcesReturnsBeforePublishingEditableText() {
        QTemporaryDir dir;
        const QByteArray bytes = QByteArray("def main(value: int):\n    return value + 2\n\n").repeated(9000);
        const QString path = writeFile(dir, "large.py", bytes);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QCOMPARE(editor.filePath(), path);
        QVERIFY(editor.isReadOnly());
        QVERIFY(editor.currentText().isEmpty());
        QVERIFY(!editor.save(nullptr));
        QCOMPARE(readFile(path), bytes);
        editor.goTo({26002, 5});
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isReadOnly(), 10000);
        QCOMPARE(editor.currentText(), QString::fromUtf8(bytes));
        QCOMPARE(editor.textCursor().blockNumber(), 26002);
        QCOMPARE(editor.textCursor().positionInBlock(), 5);
        QVERIFY(!editor.document()->isModified());
        QVERIFY(!editor.document()->isUndoAvailable());
    }

    void secondTabOpensWhileAFileLoadsAndClosingCancelsTheFirst() {
        QTemporaryDir dir;
        const QString first = writeFile(dir, "first.txt", QByteArray("alpha\n").repeated(130000));
        const QString second = writeFile(dir, "second.py", QByteArray("beta = 4\n").repeated(22000));
        auto* unneeded = new je::CodeEditor;
        QVERIFY(unneeded->loadFile(first, nullptr));
        QVERIFY(unneeded->isLoading());
        je::CodeEditor primary;
        QVERIFY(primary.loadFile(second, nullptr));
        QPointer<je::CodeEditor> split = new je::CodeEditor(&primary);
        QVERIFY(split->isLoading());
        QVERIFY(split->isReadOnly());
        split->goTo({21888, 3});
        primary.goTo({1201, 2});
        QTimer::singleShot(0, unneeded, &QObject::deleteLater);
        QTRY_VERIFY_WITH_TIMEOUT(!primary.isLoading(), 10000);
        QVERIFY(!primary.isReadOnly());
        QVERIFY(!split->isReadOnly());
        QCOMPARE(primary.textCursor().blockNumber(), 1201);
        QCOMPARE(split->textCursor().blockNumber(), 21888);
        QCOMPARE(split->currentText().toUtf8(), readFile(second));
        QVERIFY(primary.syntaxTree() && split->syntaxTree() == primary.syntaxTree());
    }

    // 背景載入和語言功能是兩回事：1 MiB 以內載入完就有語法樹與顏色，畫面也不多一條提示
    // Loading in the background and language features are separate: up to 1 MiB a file has its syntax tree and colours once
    // loaded, and no extra strip.
    void aFileLoadedInTheBackgroundHasLanguageFeatures() {
        QTemporaryDir dir;
        const QByteArray function = "def main(value: int):\n    return value + 2\n\n";
        const QString path = writeFile(dir, "module.py", function.repeated(7000));
        je::CodeEditor editor;
        editor.resize(600, 400);
        editor.show();
        QVERIFY(editor.loadFile(path, nullptr));
        QVERIFY(editor.isLargeFile());
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QVERIFY(!editor.isLargeFile());
        QVERIFY(editor.syntaxTree());
        QTRY_VERIFY_WITH_TIMEOUT(editor.syntaxTree()->tree() && !editor.syntaxTree()->isParsing(), 20000);
        QVERIFY(!editor.findChild<QToolButton*>("largeFileRetry")->isVisible());
        QVERIFY(!editor.findChild<QToolButton*>("largeFileRetry")->parentWidget()->isVisible());
        // 顏色分批上，最後一行也會有 / Colours come in batches and reach the last lines too.
        const auto coloured = [&editor](int line) {
            return !editor.document()->findBlockByNumber(line).layout()->formats().isEmpty();
        };
        QVERIFY(QTest::qWaitFor([&coloured] { return coloured(0) && coloured(20997); }, kColouringTimeoutMs));
        editor.goTo({20997, 0});
        editor.textCursor().insertText("import os\n");
        QTRY_VERIFY(coloured(20997) && coloured(20998));
    }

    // 上色排隊時插入的行不會讓其他行漏掉顏色 / Lines inserted while colouring is under way leave no line without colours.
    void editingWhileALongDocumentIsColouredLeavesNoGap() {
        constexpr int kFunctions = 4500;
        je::CodeEditor editor;
        editor.setLanguage("python");
        QTextDocument* document = editor.document();
        const QSignalSpy changes(document, &QTextDocument::contentsChanged);
        editor.setPlainText(QString("def size(value):\n    return len(value)\n").repeated(kFunctions));
        auto* highlighter = document->findChild<je::TreeSitterHighlighter*>();
        QVERIFY(highlighter);
        // 沒有另一半的三引號本來就沒有顏色 / A triple quote without its other half has no colour to begin with.
        const auto uncoloured = [document] {
            int count = 0;
            for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
                count += block.length() > 1 && block.text() != "\"\"\"" && block.layout()->formats().isEmpty();
            }
            return count;
        };
        const auto done = [&] { return !editor.syntaxTree()->isParsing() && !highlighter->isColouring() && uncoloured() == 0; };
        QTRY_VERIFY_WITH_TIMEOUT(done(), kColouringTimeoutMs);
        // 上色一批通知一次，不是一行一次 / One notification per batch of colours, not one per line.
        QVERIFY2(changes.size() < document->blockCount() / 10, qPrintable(QString::number(changes.size())));
        // 結尾先放好另一半，開頭的三引號才會讓整份都變成字串 / With its other half already at the end, the triple quote at the top
        // turns everything into a string.
        QTextCursor cursor(document);
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("\"\"\"\n");
        QTRY_VERIFY_WITH_TIMEOUT(done(), kColouringTimeoutMs);
        cursor.setPosition(0);
        cursor.insertText("\"\"\"\n");
        for (const QDeadlineTimer limit(20000); !highlighter->isColouring() && !limit.hasExpired();) {
            QCoreApplication::processEvents();
        }
        QVERIFY(highlighter->isColouring());
        cursor.setPosition(document->findBlockByNumber(kFunctions).position());
        cursor.insertText("\"\"\"\nimport os\n");
        QTRY_VERIFY_WITH_TIMEOUT(done(), kColouringTimeoutMs);
    }

    void anOutsideChangeReachesTheSyntaxTreeAsOneEdit() {
        QTemporaryDir dir;
        const QByteArray lines = QByteArray("value = 1\n").repeated(20000);
        const QString path = writeFile(dir, "module.py", lines);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QList<je::DocumentChange> changes;
        connect(editor.mirror(), &je::DocumentMirror::changed, &editor, [&changes](const je::DocumentChange& change) { changes.append(change); });
        writeFile(dir, "module.py", lines.first(100) + "class Added:\n    pass\n" + lines.mid(100));
        QVERIFY(editor.reloadFromDisk(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().start.row, 10);
        QCOMPARE(changes.first().newEnd.row - changes.first().oldEnd.row, 2);
        QCOMPARE(editor.currentText().toUtf8(), readFile(path));
        QVERIFY(!editor.isLargeFile() && !editor.document()->isModified());
        editor.undo();
        QCOMPARE(editor.currentText().toUtf8(), lines);
    }

    void languageFeaturesEndOnlyAboveTheLimit() {
        QTemporaryDir dir;
        const QByteArray row = QByteArray(63, '1') + '\n';
        const QString path = writeFile(dir, "values.py", row);
        je::CodeEditor editor;
        QSignalSpy plain(&editor, &je::CodeEditor::largeFileModeEntered);
        QVERIFY(editor.loadFile(path, nullptr));
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText(QString::fromLatin1(row).repeated(je::kBackgroundFileBytes / row.size()));
        QVERIFY(editor.save(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isSaving(), 10000);
        QVERIFY(plain.isEmpty() && !editor.isLargeFile() && editor.syntaxTree());
        editor.insertPlainText(QString::fromLatin1(row).repeated(je::kLanguageFeatureChars / row.size()));
        QVERIFY(editor.save(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isSaving(), 10000);
        QCOMPARE(plain.size(), 1);
        QVERIFY(editor.isLargeFile() && !editor.syntaxTree());
        // 太大的檔案一開始就是純文字 / A file above the limit is plain text from the start.
        je::CodeEditor second;
        QVERIFY(second.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!second.isLoading(), 10000);
        QVERIFY(second.isLargeFile() && !second.syntaxTree() && !second.isReadOnly());
    }

    void largeFileSessionRestoresAfterTheDocumentIsComplete() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "data.txt", QByteArray("example\n").repeated(27000));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        const QVariantMap state{{"line", 23000}, {"column", 4}, {"scroll", 22993}};
        je::EditingTools::restoreEditorState(&editor, state);
        QCOMPARE(je::EditingTools::editorState(&editor), state);
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(editor.textCursor().blockNumber(), 23000);
        QCOMPARE(editor.textCursor().positionInBlock(), 4);
    }

    void changesToLargeFilesReloadWithoutLosingUndo() {
        QTemporaryDir dir;
        const QByteArray before = QByteArray("one item\r\n").repeated(14000);
        const QByteArray after = QByteArray("new item\r\n").repeated(15000);
        const QString path = writeFile(dir, "change.txt", before);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(editor.lineSeparator(), QString("\r\n"));
        editor.goTo({5010, 2});
        writeFile(dir, "change.txt", after);
        QVERIFY(editor.changedOnDisk());
        QVERIFY(editor.reloadFromDisk(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(editor.currentText(), QString("new item\n").repeated(15000));
        QCOMPARE(editor.textCursor().blockNumber(), 5010);
        QVERIFY(!editor.document()->isModified());
        QVERIFY(!editor.changedOnDisk());
        editor.undo();
        QCOMPARE(editor.currentText(), QString("one item\n").repeated(14000));
        QVERIFY(editor.document()->isModified());
    }

    void readOnlyPagesCannotOverwriteTheOriginalAndNavigateBySourceLine() {
        QTemporaryDir dir;
        const QByteArray input = QByteArray("key\n").repeated(138000) + "last\n";
        const QString path = writeFile(dir, "many.txt", input);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        editor.goTo({138000, 1});
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QVERIFY(editor.isReadOnly());
        QCOMPARE(editor.textCursor().block().text(), QString("last"));
        QCOMPARE(editor.lspPosition(editor.textCursor().position()).line, 138000);
        QCOMPARE(je::EditingTools::editorState(&editor).value("line").toInt(), 138000);
        QCOMPARE(editor.textCursor().positionInBlock(), 1);
        const auto* page = editor.findChild<QSpinBox*>();
        QVERIFY(page && page->value() == page->maximum());
        QTest::keyClick(&editor, Qt::Key_Tab);
        QVERIFY(!editor.document()->isModified());
        QVERIFY(!editor.save(nullptr));
        QCOMPARE(readFile(path), input);
        editor.goTo({0, 0});
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QCOMPARE(page->value(), 1);
        QCOMPARE(editor.textCursor().position(), 0);
    }

    void workspaceSaveReturnsBeforeCommittingAndKeepsLaterEdits() {
        QTemporaryDir dir;
        const QByteArray original = QByteArray("\xEF\xBB\xBF") + QByteArray("alpha = 3\r\n").repeated(16000);
        const QString path = writeFile(dir, "report.py", original);
        je::MainWindow window;
        je::CodeEditor* editor = window.openFile(path);
        QVERIFY(editor && editor->isLoading());
        QTRY_VERIFY_WITH_TIMEOUT(!editor->isLoading(), 10000);
        QVERIFY(!editor->isReadOnly());
        QVERIFY(editor->syntaxTree());
        // 在背景載入的檔案和小檔案一樣接上語言伺服器 / A file loaded in the background gets a language server like a small one.
        QVERIFY(editor->findChild<je::EditorLsp*>(QString(), Qt::FindDirectChildrenOnly));
        editor->insertPlainText("first\n");
        QSignalSpy done(editor, &je::CodeEditor::saveFinished);
        QSignalSpy errors(editor, &je::CodeEditor::fileError);
        for (QAction* action : window.findChildren<QAction*>()) {
            if (action->shortcut() == QKeySequence::Save) {
                action->trigger();
                break;
            }
        }
        QVERIFY(editor->isSaving());
        editor->insertPlainText("later\n");
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QVERIFY2(done.first().first().toBool(), errors.isEmpty() ? "Missing error" : qPrintable(errors.first().first().toString()));
        QCOMPARE(readFile(path), QByteArray("\xEF\xBB\xBF") + "first\r\n" + original.mid(3));
        QVERIFY(editor->document()->isModified());
        QVERIFY(editor->currentText().startsWith("first\nlater\n"));
    }

    void largeSaveCleanupIsUndoableAndMatchesTheWrittenFile() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "cleanup.txt", QByteArray("unchanged  \r\n").repeated(16000));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText("last line   ");
        editor.moveCursor(QTextCursor::Start);
        const QString original = editor.currentText();
        QSignalSpy saved(&editor, &je::CodeEditor::saveFinished);
        QVERIFY(editor.save(nullptr));
        QVERIFY(editor.isSaving());
        QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 10000);
        QCOMPARE(saved.first().first().toBool(), true);
        QVERIFY(!editor.isSaving());
        QVERIFY(editor.currentText().endsWith("last line\n"));
        QVERIFY(editor.currentText().startsWith("unchanged  \n"));
        QCOMPARE(readFile(path), QString(editor.currentText()).replace("\n", "\r\n").toUtf8());
        QVERIFY(!editor.document()->isModified());
        editor.undo();
        QCOMPARE(editor.currentText(), original);
    }

    void externalWritesWinOverPendingEditorSaves() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "shared.txt", QByteArray("initial\n").repeated(19000));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        editor.insertPlainText("unsaved\n");
        writeFile(dir, "shared.txt", "another program\n");
        QSignalSpy saved(&editor, &je::CodeEditor::saveFinished);
        QSignalSpy error(&editor, &je::CodeEditor::fileError);
        QVERIFY(editor.save(nullptr));
        QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 10000);
        QCOMPARE(saved.first().first().toBool(), false);
        QCOMPARE(error.count(), 1);
        QVERIFY(editor.document()->isModified());
        QVERIFY(editor.currentText().startsWith("unsaved\n"));
        QCOMPARE(readFile(path), QByteArray("another program\n"));
    }

    void closingDuringAnExplicitSaveResumesAfterCommit() {
        QTemporaryDir dir;
        const QByteArray original = QByteArray("old\n").repeated(36000);
        const QString path = writeFile(dir, "report.txt", original);
        je::MainWindow window;
        QPointer<je::CodeEditor> editor = window.openFile(path);
        QVERIFY(editor);
        QTRY_VERIFY_WITH_TIMEOUT(!editor->isLoading(), 10000);
        editor->insertPlainText("new\n");
        QVERIFY(editor->save(nullptr));
        QVERIFY(editor->isSaving());
        auto* tabs = window.findChild<QTabWidget*>();
        for (auto* candidate : window.findChildren<QTabWidget*>()) {
            if (candidate->indexOf(editor) >= 0) {
                tabs = candidate;
                break;
            }
        }
        QVERIFY(tabs && tabs->indexOf(editor) >= 0);
        emit tabs->tabCloseRequested(tabs->indexOf(editor));
        QVERIFY(editor);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isNull(), 10000);
        QCOMPARE(readFile(path), QByteArray("new\n") + original);
    }

    void historyListWaitsForAllOriginalDiskSnapshots() {
        QTemporaryDir dir;
        const QByteArray bytes = QByteArray("entry\r\n").repeated(22000);
        const QString path = writeFile(dir, "history.txt", bytes);
        je::LocalHistory history(dir.filePath("history-store"));
        je::CodeEditor editor;
        connect(&editor, &je::CodeEditor::diskSnapshot, &editor, [&history](const QString& file, const QByteArray& snapshot) {
            history.recordAsync(file, snapshot);
        });
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        editor.insertPlainText("added\n");
        QVERIFY(editor.save(nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isSaving(), 10000);
        je::LocalHistoryDialog dialog(&history, path, [&editor] { return editor.currentText(); }, [](const je::HistoryTexts&) {});
        auto* rows = dialog.findChild<QListWidget*>();
        QVERIFY(rows);
        QVERIFY(!rows->isEnabled());
        QTRY_VERIFY(rows->isEnabled());
        QCOMPARE(rows->count(), 2);
        const auto revisions = history.revisions(path);
        QCOMPARE(history.content(revisions.first()), "added\r\n" + bytes);
        QCOMPARE(history.content(revisions.last()), bytes);
    }

    void denseDocumentsShareAnEditBudgetAndCanRetryInPlace() {
        QTemporaryDir dir;
        std::vector<std::unique_ptr<je::CodeEditor>> editors;
        const QByteArray dense = QByteArray("k\n").repeated(90000);
        for (int i = 0; i < 3; ++i) {
            auto editor = std::make_unique<je::CodeEditor>();
            QVERIFY(editor->loadFile(writeFile(dir, QString("dense%1.txt").arg(i), dense), nullptr));
            editors.push_back(std::move(editor));
        }
        je::CodeEditor* paged = nullptr;
        int editable = 0;
        for (const auto& editor : editors) {
            QTRY_VERIFY_WITH_TIMEOUT(!editor->isLoading(), 20000);
            if (editor->isPaged()) {
                paged = editor.get();
            } else if (!editor->isReadOnly()) {
                ++editable;
            }
        }
        QVERIFY(paged);
        QCOMPARE(editable, 2);
        auto* retry = paged->findChild<QToolButton*>("largeFileRetry");
        QVERIFY(retry && !retry->isHidden());
        paged->goTo({84000, 1});
        QTRY_VERIFY_WITH_TIMEOUT(!paged->isLoading(), 10000);
        QVERIFY(paged->isPaged());
        for (auto& editor : editors) {
            if (editor.get() != paged) {
                editor.reset();
                break;
            }
        }
        retry->click();
        QTRY_VERIFY_WITH_TIMEOUT(!paged->isLoading(), 20000);
        QVERIFY(!paged->isPaged());
        QVERIFY(!paged->isReadOnly());
        QCOMPARE(paged->currentText().toUtf8(), dense);
        QCOMPARE(paged->textCursor().blockNumber(), 84000);
        QCOMPARE(paged->textCursor().positionInBlock(), 1);
        QVERIFY(!paged->document()->isModified());
    }

    void failedReopenNeverMakesAPartialPageWritable() {
        QTemporaryDir dir;
        const QByteArray input = QByteArray("hello\n").repeated(120000);
        const QString path = writeFile(dir, "original.txt", input);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), 10000);
        QVERIFY(editor.isPaged());
        QVERIFY(!editor.loadFile(dir.filePath("missing.txt"), nullptr));
        QVERIFY(editor.isReadOnly());
        QVERIFY(editor.isPaged());
        QVERIFY(!editor.save(nullptr));
        QCOMPARE(readFile(path), input);
        const auto other = writeFile(dir, "other.txt", "new file\n");
        QVERIFY(editor.loadFile(other, nullptr));
        QVERIFY(!editor.isLargeFile());
        QVERIFY(!editor.isReadOnly());
        QCOMPARE(editor.currentText(), QString("new file\n"));
    }

    void savingStripsChangedTrailingSpacesAndEndsWithALineBreak() {
        // 用暫存的設定資料夾，預設值就是 PyCharm 的：只整理改過的行、結尾補換行
        // A throw-away settings folder, so PyCharm's defaults apply: changed lines only, final newline.
        QTemporaryDir config;
        const QByteArray previousConfig = qgetenv("JEDITOR_CONFIG_DIR");
        qputenv("JEDITOR_CONFIG_DIR", config.path().toUtf8());
        QTemporaryDir dir;
        const QString path = writeFile(dir, "t.py", "keep = 1   \nb = 2");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTextCursor cursor(editor.document());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("\nnew = 3  ");
        placeCursor(editor, 0);
        QVERIFY(editor.save(nullptr));
        QCOMPARE(readFile(path), QByteArray("keep = 1   \nb = 2\nnew = 3\n"));
        QCOMPARE(editor.currentText(), QString("keep = 1   \nb = 2\nnew = 3\n"));
        editor.setCleanUpOnSave(false);
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("x  ");
        QVERIFY(editor.save(nullptr));
        QCOMPARE(readFile(path), QByteArray("keep = 1   \nb = 2\nnew = 3\nx  "));
        qputenv("JEDITOR_CONFIG_DIR", previousConfig);
    }

    void lineEndingsAndTheBomSurviveASave() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "crlf.py", "\xEF\xBB\xBFx = 1\r\ny = 2\r\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QCOMPARE(editor.currentText(), QString("x = 1\ny = 2\n"));
        QCOMPARE(editor.languageId(), QString("python"));
        QVERIFY(editor.save(nullptr));
        QCOMPARE(readFile(path), QByteArray("\xEF\xBB\xBFx = 1\r\ny = 2\r\n"));
    }

    void aLoadedPythonFileIsColouredAndRecolouredAfterAnEdit() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "colour.py", "x = 1\ny = 2\n\"\"\"\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        const auto formatsOf = [&editor](int blockNumber) {
            return editor.document()->findBlockByNumber(blockNumber).layout()->formats();
        };
        QTRY_VERIFY(!formatsOf(0).isEmpty());
        // 開頭插入三引號，和結尾落單的那個配成一對：y 那行變成字串，雖然沒被編輯也要重新上色
        // A triple quote at the top pairs with the stray one at the end: the y line becomes a string and
        // must be recoloured although it was not edited.
        const QList<QTextLayout::FormatRange> before = formatsOf(2);
        QTextCursor cursor(editor.document());
        cursor.insertText("\"\"\"\n");
        QTRY_VERIFY(formatsOf(2).size() == 1 && formatsOf(2) != before);
        QCOMPARE(formatsOf(2).first().length, 5);
    }

    void enterAfterAColonIndentsAndAfterReturnDedents() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("def f():");
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QTest::keyClicks(&editor, "return 1");
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), QString("def f():\n    return 1\n"));
    }

    void withoutALanguageEnterOnlyKeepsTheIndent() {
        je::CodeEditor editor;
        editor.setPlainText("    return 1");
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), QString("    return 1\n    "));
    }

    void bracketsAndQuotesArePairedAndSteppedOver() {
        je::CodeEditor editor;
        QTest::keyClicks(&editor, "print(");
        QCOMPARE(editor.toPlainText(), QString("print()"));
        QTest::keyClicks(&editor, "'a");
        QCOMPARE(editor.toPlainText(), QString("print('a')"));
        QTest::keyClicks(&editor, "')");
        QCOMPARE(editor.toPlainText(), QString("print('a')"));
        QCOMPARE(editor.textCursor().position(), 10);
    }

    void backspaceInIndentationRemovesAWholeStep() {
        je::CodeEditor editor;
        editor.setPlainText("        x");
        placeCursor(editor, 8);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QString("    x"));
    }

    void commentsToggleOnAndOffAtTheSmallestIndent() {
        je::CodeEditor editor;
        editor.setPlainText("if x:\n    y()\n");
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(0);
        cursor.setPosition(12, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        editor.toggleComment();
        QCOMPARE(editor.toPlainText(), QString("# if x:\n#     y()\n"));
        editor.toggleComment();
        QCOMPARE(editor.toPlainText(), QString("if x:\n    y()\n"));
    }

    void linesDuplicateDeleteAndMove() {
        je::CodeEditor editor;
        editor.setPlainText("a\nb\nc");
        placeCursor(editor, 2);
        editor.duplicateLine();
        QCOMPARE(editor.toPlainText(), QString("a\nb\nb\nc"));
        editor.deleteLines();
        QCOMPARE(editor.toPlainText(), QString("a\nb\nc"));
        placeCursor(editor, 4);
        editor.moveLines(-1);
        QCOMPARE(editor.toPlainText(), QString("a\nc\nb"));
        QCOMPARE(editor.textCursor().blockNumber(), 1);
    }

    void ctrlYRedoesAsInTheUsersKeymap() {
        je::CodeEditor editor;
        editor.setPlainText("keep\n");
        placeCursor(editor, 4);
        QTest::keyClicks(&editor, "x");
        editor.undo();
        QTest::keyClick(&editor, Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), QString("keepx\n"));
    }

    void shiftEnterAndCtrlAltEnterOpenLinesWithoutBreakingThisOne() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("    if x:\n");
        placeCursor(editor, 5);
        QTest::keyClick(&editor, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(editor.toPlainText(), QString("    if x:\n        \n"));
        QCOMPARE(editor.textCursor().blockNumber(), 1);
        placeCursor(editor, 2);
        QTest::keyClick(&editor, Qt::Key_Return, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(editor.toPlainText(), QString("    \n    if x:\n        \n"));
        QCOMPARE(editor.textCursor().position(), 4);
    }

    void reservedShortcutsAreLeftToTheWindow() {
        je::CodeEditor editor;
        je::CodeEditor::setReservedShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y)});
        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Y, Qt::ControlModifier);
        QApplication::sendEvent(&editor, &override);
        QVERIFY(!override.isAccepted());
        je::CodeEditor::setReservedShortcuts({});
    }

    void multiLinePastesAreIndentedToTheCaret() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("def f():\n    \n");
        placeCursor(editor, 13);
        QGuiApplication::clipboard()->setText("if a:\n    b()\n");
        editor.paste();
        QCOMPARE(editor.toPlainText(), QString("def f():\n    if a:\n        b()\n    \n"));
    }

    void anUnmodifiedFileReloadsFromDiskWithUndo() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "r.py", "a = 1\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QVERIFY(!editor.changedOnDisk());
        writeFile(dir, "r.py", "a = 22\n");
        QVERIFY(editor.changedOnDisk());
        QVERIFY(editor.reloadFromDisk(nullptr));
        QCOMPARE(editor.currentText(), QString("a = 22\n"));
        QVERIFY(!editor.document()->isModified());
        QVERIFY(!editor.changedOnDisk());
        editor.undo();
        QCOMPARE(editor.currentText(), QString("a = 1\n"));
    }

    void languagesWithOnlyBlockCommentsWrapTheSelection() {
        je::CodeEditor editor;
        editor.setLanguage("html");
        editor.setPlainText("  <p>a</p>\n  <p>b</p>");
        editor.selectAll();
        editor.toggleComment();
        QCOMPARE(editor.toPlainText(), QString("  <!--<p>a</p>\n  <p>b</p>-->"));
        editor.selectAll();
        editor.toggleComment();
        QCOMPARE(editor.toPlainText(), QString("  <p>a</p>\n  <p>b</p>"));
    }

    void onlyLanguagesThatAskForItIndentAfterAColon() {
        je::CodeEditor markdown;
        markdown.setLanguage("markdown");
        markdown.setPlainText("Note:");
        placeCursor(markdown, 5);
        QTest::keyClick(&markdown, Qt::Key_Return);
        QCOMPARE(markdown.toPlainText(), QString("Note:\n"));
        je::CodeEditor python;
        python.setLanguage("python");
        python.setPlainText("if x:  # why");
        placeCursor(python, 12);
        QTest::keyClick(&python, Qt::Key_Return);
        QCOMPARE(python.toPlainText(), QString("if x:  # why\n    "));
    }

    void lspPositionsRoundTripAndClampToTheLine() {
        je::CodeEditor editor;
        editor.setPlainText("名稱\nab");
        QCOMPARE(editor.positionAt({1, 1}), 4);
        QCOMPARE(editor.positionAt({0, 99}), 2);
        QCOMPARE(editor.lspPosition(4), (je::LspPosition{1, 1}));
    }

    void gitChangeMarkersAreKeptAndPainted() {
        je::CodeEditor editor;
        editor.setPlainText("a\nb\nc\n");
        const QList<je::LineChange> changes = {{0, 1, je::LineChangeKind::Added}, {2, 0, je::LineChangeKind::Deleted},
                                               {99, 5, je::LineChangeKind::Modified}};
        editor.setLineChanges(changes);
        QCOMPARE(editor.lineChanges(), changes);
        editor.resize(400, 200);
        // 超出文件範圍的變更不能讓繪製出錯 / A change past the end of the document must not break painting.
        QVERIFY(!editor.grab().isNull());
    }

    void textEditsApplyAsOneUndoStep() {
        je::CodeEditor editor;
        editor.setPlainText("x = 1\nprint(x)");
        editor.applyTextEdits({{{{0, 0}, {0, 1}}, "y"}, {{{1, 6}, {1, 7}}, "y"}});
        QCOMPARE(editor.toPlainText(), QString("y = 1\nprint(y)"));
        editor.undo();
        QCOMPARE(editor.toPlainText(), QString("x = 1\nprint(x)"));
    }

    void findMatchesHonourScopeAndCancellation() {
        const QRegularExpression pattern("a");
        const auto all = je::FindBar::collectMatches("a a a", pattern, -1, -1);
        QCOMPARE(all.total, 3);
        QCOMPARE(all.spans.first(), std::pair(0, 1));
        const auto scoped = je::FindBar::collectMatches("a a a", pattern, 1, 4);
        QCOMPARE(scoped.total, 1);
        QCOMPARE(scoped.spans.first(), std::pair(2, 3));
        const std::atomic_bool cancelled(true);
        QCOMPARE(je::FindBar::collectMatches("a a a", pattern, -1, -1, &cancelled).total, 0);
        // 標示有上限，總數照算 / Highlights are capped; the total is still counted.
        const auto many = je::FindBar::collectMatches(QString("a").repeated(je::FindBar::kMaxHighlights + 5), pattern, -1, -1);
        QCOMPARE(many.total, je::FindBar::kMaxHighlights + 5);
        QCOMPARE(many.spans.size(), qsizetype(je::FindBar::kMaxHighlights));
    }

    void replaceOneStaysInsideTheOriginalSelection() {
        je::CodeEditor editor;
        editor.setPlainText("foo\nfoo");
        selectRange(editor, 0, 4);
        je::FindBar bar;
        bar.setEditor(&editor);
        bar.showBar(true);
        bar.findChild<QLineEdit*>("findText")->setText("foo");
        selectRange(editor, 4, 7);
        findButton(bar, "Replace")->click();
        QCOMPARE(editor.currentText(), QString("foo\nfoo"));
        QCOMPARE(editor.textCursor().selectionStart(), 0);
        findButton(bar, "Replace")->click();
        QCOMPARE(editor.currentText(), QString("\nfoo"));
    }

    void selectionModeNeverWidensToAnotherDocument() {
        je::CodeEditor first;
        je::CodeEditor second;
        first.setPlainText("foo\nfoo");
        second.setPlainText("foo foo");
        selectRange(first, 0, 4);
        je::FindBar bar;
        bar.setEditor(&first);
        bar.showBar(true);
        bar.findChild<QLineEdit*>("findText")->setText("foo");
        bar.setEditor(&second);
        findButton(bar, "Replace all")->click();
        QCOMPARE(second.currentText(), QString("foo foo"));
        bar.setEditor(&first);
        findButton(bar, "Replace all")->click();
        QCOMPARE(first.currentText(), QString("\nfoo"));
    }

    void replaceAllKeepsWordBoundariesOutsideTheScope() {
        je::CodeEditor editor;
        editor.setPlainText("scatter");
        selectRange(editor, 1, 4);
        je::FindBar bar;
        bar.setEditor(&editor);
        bar.showBar(true);
        findButton(bar, "In selection")->click();
        findButton(bar, "Words")->click();
        findButton(bar, "Replace all")->click();
        QCOMPARE(editor.currentText(), QString("scatter"));
        QVERIFY(!editor.document()->isModified());
    }

    void regexReplacementUsesTheHighlightedCaptures() {
        je::CodeEditor editor;
        editor.setPlainText("xa xa");
        je::FindBar bar;
        bar.setEditor(&editor);
        bar.showBar(true);
        auto* find = bar.findChild<QLineEdit*>("findText");
        findButton(bar, "Regex")->click();
        find->setText("(?<=(x))(a)");
        for (auto* field : bar.findChildren<QLineEdit*>()) {
            if (field != find) {
                field->setText("\\2\\1");
            }
        }
        bar.findNext(false);
        findButton(bar, "Replace")->click();
        QCOMPARE(editor.currentText(), QString("xax xa"));
        findButton(bar, "Replace all")->click();
        QCOMPARE(editor.currentText(), QString("xaxx xax"));
        editor.undo();
        QCOMPARE(editor.currentText(), QString("xax xa"));
    }

    void zeroLengthMatchesAreSkippedForNavigationAndReplaceAll() {
        je::CodeEditor editor;
        editor.setPlainText("baa");
        je::FindBar bar;
        bar.setEditor(&editor);
        bar.showBar(true);
        findButton(bar, "Regex")->click();
        auto* find = bar.findChild<QLineEdit*>("findText");
        find->setText("a*");
        for (auto* field : bar.findChildren<QLineEdit*>()) {
            if (field != find) {
                field->setText("!");
            }
        }
        bar.findNext(false);
        QCOMPARE(editor.textCursor().selectedText(), QString("aa"));
        findButton(bar, "Replace all")->click();
        QCOMPARE(editor.currentText(), QString("b!"));
    }

    void navigationBeyondTheHighlightsKeepsNonOverlappingMatches() {
        je::CodeEditor editor;
        constexpr int middle = 4 * je::FindBar::kMaxHighlights;
        editor.setPlainText(QString("a").repeated(middle + 4));
        je::FindBar bar;
        bar.setEditor(&editor);
        bar.showBar(false);
        bar.findChild<QLineEdit*>("findText")->setText("aa");
        placeCursor(editor, middle + 1);
        bar.findNext(false);
        QCOMPARE(editor.textCursor().selectionStart(), middle + 2);
        bar.findNext(false);
        QCOMPARE(editor.textCursor().selectionStart(), 0);
        bar.findNext(true);
        QCOMPARE(editor.textCursor().selectionStart(), middle + 2);
    }

    void findBarCountsSmallDocumentsAtOnceAndLargeOnesOnAWorker() {
        je::CodeEditor editor;
        editor.setPlainText("x = x\n");
        je::FindBar bar;
        bar.setEditor(&editor);
        bar.showBar(false);
        auto* find = bar.findChild<QLineEdit*>("findText");
        auto* count = bar.findChild<QLabel*>("findCount");
        QVERIFY(find && count);
        find->setText("x");
        QCOMPARE(count->text(), QString("2 match(es)"));
        const QString line = "alpha beta\n";
        const int lines = je::FindBar::kSyncSearchChars / static_cast<int>(line.size()) + 10;
        editor.setPlainText(line.repeated(lines));
        find->setText("beta");
        QCOMPARE(count->text(), QString("…"));
        // 換了條件，前一次的結果就作廢 / Changing the pattern voids the previous search.
        find->setText("alpha");
        QTRY_COMPARE(count->text(), QString("%1 match(es)").arg(lines));
        QVERIFY(editor.extraSelections().size() > je::FindBar::kMaxHighlights);
        QVERIFY(editor.extraSelections().size() < 2 * je::FindBar::kMaxHighlights);
        QTextCursor start(editor.document());
        start.insertText("alpha ");
        QTRY_COMPARE(count->text(), QString("%1 match(es)").arg(lines + 1));
    }

    void gutterClicksStayOutOfTheHostAndTextNavigation() {
        struct Host final : QWidget {
            int presses = 0;
            int releases = 0;
            void mousePressEvent(QMouseEvent*) override { ++presses; }
            void mouseReleaseEvent(QMouseEvent*) override { ++releases; }
        } host;
        je::CodeEditor editor(&host);
        host.resize(600, 400);
        editor.resize(host.size());
        editor.setPlainText("sample = 1\n");
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        QSignalSpy jump(&editor, &je::CodeEditor::definitionRequested);
        const auto y = editor.cursorRect(QTextCursor(editor.document())).center().y();
        QTest::mouseClick(editor.gutter(), Qt::LeftButton, Qt::ControlModifier, {1, y});
        QCOMPARE(jump.size(), 0);
        QCOMPARE(host.presses, 0);
        QCOMPARE(host.releases, 0);
        QTest::mouseClick(editor.viewport(), Qt::LeftButton, Qt::ControlModifier, {1, y});
        QCOMPARE(jump.size(), 1);
    }

    void foldColumnGrowsWithTheEditorFont() {
        je::CodeEditor editor;
        editor.setPlainText("if x:\n    a\n    b\nc\n");
        QFont big = editor.font();
        big.setPixelSize(40);
        editor.setFont(big);
        editor.resize(600, 400);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        editor.folding()->setRanges({{0, 2}});
        QVERIFY(editor.folding()->isFoldStart(0));
        // 摺疊欄與行號留白都以 12 像素設計，隨字型等比放大 / Both the fold column and the padding scale from 12 pixels.
        constexpr int kDesign = 12;
        constexpr double kDesignLine = 16.0;
        const int column = std::max(kDesign, qRound(kDesign * editor.fontMetrics().height() / kDesignLine));
        QVERIFY(column > kDesign + 2);
        QWidget* gutter = editor.gutter();
        // 點在舊的 12 像素欄位左邊，但仍在放大後的摺疊欄裡 / Left of the old 12-pixel column, inside the scaled one.
        const int x = gutter->width() - 2 * column + 1;
        const int y = editor.cursorRect(QTextCursor(editor.document())).center().y();
        QTest::mouseClick(gutter, Qt::LeftButton, {}, QPoint(x, y));
        QVERIFY(editor.folding()->isFolded(0));
    }
};

QTEST_MAIN(TestCodeEditor)
#include "test_code_editor.moc"
