#include "core/BackgroundTasks.h"
#include "core/LspClient.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/MainWindow.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCompleter>
#include <QFile>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QtTest>

#include <memory>

namespace {

QString writeJson(const QTemporaryDir& folder, const QByteArray& contents) {
    QFile file(folder.filePath("sample.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) {
        return {};
    }
    return file.fileName();
}

void stopServer(je::LspClient* client) {
    if (client && client->isRunning()) {
        QSignalSpy stopped(client, &je::LspClient::stopped);
        client->stop();
        if (stopped.isEmpty()) {
            stopped.wait();
        }
    }
}

int request(je::EditorLsp* link, je::LspClient* client) {
    QSignalSpy sent(client, &je::LspClient::messageSent);
    link->requestCompletion(true);
    for (const auto& event : sent) {
        const auto message = event.first().toJsonObject();
        if (message.value("method") == "textDocument/completion") {
            return message.value("id").toInt(-1);
        }
    }
    return -1;
}

struct Session {
    Session(const QByteArray& text = "tr") {
        manager.setProjectRoot(dir.path());
        if (!editor.loadFile(writeJson(dir, text), nullptr)) {
            return;
        }
        link = new je::EditorLsp(&editor, &manager);
        editor.show();
        editor.moveCursor(QTextCursor::End);
        client = manager.clientFor("json");
        chooser = editor.findChild<QCompleter*>();
    }

    ~Session() { stopServer(client); }

    bool ready() const {
        return client && chooser && link->supports("completionProvider") && editor.hasFocus();
    }

    int submit(const QJsonArray& items) {
        const int id = request(link, client);
        if (id >= 0) {
            client->processMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", items}});
        }
        return id;
    }

    QTemporaryDir dir;
    je::LspManager manager;
    je::CodeEditor editor;
    je::EditorLsp* link = nullptr;
    QPointer<je::LspClient> client;
    QCompleter* chooser = nullptr;
};

// 用信號量固定工作佇列，讓編輯、取消與回覆的先後順序不取決於機器速度。
// Hold the worker queue so edits and cancellation have a deterministic order relative to replies.
struct PausedPool {
    PausedPool() {
        pool->setMaxThreadCount(1);
        worker = QtConcurrent::run(pool, [this] {
            started.release();
            resume.tryAcquire(1, 10000);
        });
    }
    ~PausedPool() {
        resume.release();
        worker.waitForFinished();
        pool->setMaxThreadCount(original);
    }

    QThreadPool* pool = QThreadPool::globalInstance();
    int original = pool->maxThreadCount();
    QSemaphore started;
    QSemaphore resume;
    QFuture<void> worker;
};

// macOS 的 offscreen 平台會啟用每個顯示的視窗，連補全彈窗也一樣；而 macOS 的 QApplication 在彈窗開著時不忽略啟用變更，
// 於是彈窗成了作用中視窗，關閉時 Qt 清掉編輯器的焦點，補全也跟著取消。真的 Cocoa 不會啟用彈窗，所以把作用中視窗
// 還給編輯器，按鍵才和真機一樣。其他平台不做任何事。
// macOS's offscreen platform activates every window it shows, the completion popup included, and on macOS
// QApplication does not ignore activation changes while a popup is open. The popup becomes the active window, so
// hiding it clears the editor's focus and cancels the completion. Real Cocoa never activates a popup, so hand the
// activation back to the editor and the keys behave as on a real Mac. Nothing happens on other platforms.
bool keepEditorActive(QWidget* editor, const QWidget* popup) {
#ifdef Q_OS_MACOS
    constexpr int kPopupActivationMs = 1000;
    // offscreen 一定會送出彈窗的啟用；先等它處理完，免得它在之後才蓋掉編輯器的啟用
    // The offscreen platform always posts the popup's activation: let it land first so it cannot override ours later.
    static_cast<void>(QTest::qWaitFor([popup] { return QGuiApplication::focusWindow() == popup->windowHandle(); },
                                      kPopupActivationMs));
    editor->activateWindow();
    return QTest::qWaitFor([editor] { return QApplication::activeWindow() == editor->window(); });
#else
    Q_UNUSED(editor)
    Q_UNUSED(popup)
    return true;
#endif
}

QString logLine(const je::MainWindow& window, const QString& term) {
    for (auto* output : window.findChildren<QPlainTextEdit*>()) {
        if (output->isReadOnly() && output->toPlainText().contains(term)) {
            return output->toPlainText();
        }
    }
    return {};
}

}  // namespace

class TestCompletionUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        auto settings = je::openSettings();
        settings->setValue("lsp/json", QStringLiteral("\"") + QString::fromUtf8(JEDITOR_TEST_DOCS) + u'"');
        settings->sync();
    }

    void realServerShowsOnlyMatchesAndLogsItsSortOrder() {
        QTemporaryDir dir;
        const auto restore = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        const auto stop = qScopeGuard([&] { stopServer(window.findChild<je::LspClient*>()); });
        window.openProject(dir.path());
        auto* editor = window.openFile(writeJson(dir, "tr"));
        window.show();
        QVERIFY(editor);
        editor->moveCursor(QTextCursor::End);
        editor->setFocus();
        QTRY_VERIFY(editor->hasFocus());
        auto* link = editor->findChild<je::EditorLsp*>();
        auto* chooser = editor->findChild<QCompleter*>();
        QVERIFY(link && chooser);
        QTRY_VERIFY(link->supports("completionProvider"));
        QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(editor, chooser->popup()));
        QCOMPARE(chooser->completionCount(), 1);
        QVERIFY(chooser->currentCompletion().contains("true"));
        QTest::keyClick(editor, Qt::Key_W, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
        const auto log = logLine(window, "sortText=");
        QVERIFY2(log.contains("sortText=true"), qPrintable(log));
        QVERIFY(!log.contains("sortText=false"));
        QTest::keyClick(chooser->popup(), Qt::Key_W, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(logLine(window, "sortText=").count("sortText=true"), 2);
        QCOMPARE(editor->toPlainText(), QString("tr"));
        QTest::keyClick(chooser->popup(), Qt::Key_Return);
        QTRY_COMPARE(editor->toPlainText(), QString("true"));
        editor->undo();
        QCOMPARE(editor->toPlainText(), QString("tr"));
        QTest::keyClick(editor, Qt::Key_W, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(logLine(window, "sortText=").count("sortText=true"), 2);
    }

    void largeRepliesAreBoundedAndKeepTheBestServerRanks() {
        Session session("item");
        QTRY_VERIFY(session.ready());
        QJsonArray entries;
        for (int i = 10000; i > 0; --i) {
            entries.append(QJsonObject{{"label", QString("item%1").arg(i)}, {"sortText", QString("%1").arg(i, 6, 10, u'0')}});
        }
        const int id = request(session.link, session.client);
        QVERIFY(id >= 0);
        auto* chooser = session.chooser;
        QSignalSpy published(chooser->model(), &QAbstractItemModel::modelReset);
        QElapsedTimer delivery;
        delivery.start();
        session.client->processMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", entries}});
        qInfo() << "completion submission ns" << delivery.nsecsElapsed();
        QVERIFY(!chooser->popup()->isVisible());
        QVERIFY(published.wait());
        qInfo() << "completion ready ns" << delivery.nsecsElapsed();
        QVERIFY(chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, chooser->popup()));
        QCOMPARE(chooser->model()->rowCount(), 300);
        QCOMPARE(chooser->currentCompletion(), QString("item1"));
        const QStringList weights = session.link->completionWeights().split(u'\n', Qt::SkipEmptyParts);
        QCOMPARE(weights.size(), 300);
        QVERIFY(weights.first().contains("rank=1 sortText=000001 source=9999 label=item1 "));
        QVERIFY(weights.last().contains("rank=300 sortText=000300 source=9700 label=item300 "));
        QTest::keyClick(chooser->popup(), Qt::Key_Down);
        QTest::keyClick(chooser->popup(), Qt::Key_Return);
        QCOMPARE(session.editor.toPlainText(), QString("item2"));
    }

    void editsCancelServerRequestsEvenWhenTheCaretMovesForward() {
        Session session;
        QTRY_VERIFY(session.ready());
        const int id = request(session.link, session.client);
        QVERIFY(id >= 0);
        QSignalSpy sent(session.client, &je::LspClient::messageSent);
        session.editor.insertPlainText("u");
        bool cancelled = false;
        for (const auto& event : sent) {
            const auto message = event.first().toJsonObject();
            if (message.value("method") == "$/cancelRequest") {
                cancelled |= message.value("params").toObject().value("id").toInt(-1) == id;
            }
        }
        QVERIFY(cancelled);
        const QJsonArray stale{QJsonObject{{"label", "true"}}};
        session.client->processMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", stale}});
        QVERIFY(!session.chooser->popup()->isVisible());
        QCOMPARE(session.editor.toPlainText(), QString("tru"));
    }

    void movingAwayAndBackDoesNotReviveAnOldReply() {
        Session session;
        QTRY_VERIFY(session.ready());
        PausedPool pause;
        QTRY_VERIFY(pause.started.available() > 0);
        QSignalSpy published(session.chooser->model(), &QAbstractItemModel::modelReset);
        QVERIFY(session.submit({QJsonObject{{"label", "true"}}}) >= 0);
        session.editor.moveCursor(QTextCursor::Start);
        session.editor.moveCursor(QTextCursor::End);
        QVERIFY(session.submit({QJsonObject{{"label", "trust"}}}) >= 0);
        pause.resume.release();
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QCOMPARE(published.size(), 1);
        QCOMPARE(session.chooser->currentCompletion(), QString("trust"));
        session.editor.insertPlainText("u");
        QVERIFY(!session.chooser->popup()->isVisible());
        QVERIFY(session.link->completionWeights().isEmpty());
    }

    void slowRankingCanBeCancelledAndTheNextQueryStillWorks() {
        Session session;
        QTRY_VERIFY(session.ready());
        auto& tasks = je::BackgroundTasks::instance();
        QTRY_VERIFY(tasks.active().isEmpty());
        PausedPool pause;
        QTRY_VERIFY(pause.started.available() > 0);
        QVERIFY(session.submit({QJsonObject{{"label", "true"}}}) >= 0);
        QTRY_COMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().constFirst().id);
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 1000);
        pause.resume.release();
        QVERIFY(!session.chooser->popup()->isVisible());
        QVERIFY(session.submit({QJsonObject{{"label", "trust"}}}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QCOMPARE(session.chooser->currentCompletion(), QString("trust"));
    }

    void automaticCompletionRefreshesWhileTypingInThePopup() {
        Session session("t");
        QTRY_VERIFY(session.ready());
        QTest::keyClick(&session.editor, Qt::Key_R);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        QCOMPARE(session.chooser->currentCompletion(), QString("true"));
        QTest::keyClick(session.chooser->popup(), Qt::Key_U);
        QCOMPARE(session.editor.toPlainText(), QString("tru"));
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        QCOMPARE(session.chooser->completionCount(), 1);
        QTest::keyClick(session.chooser->popup(), Qt::Key_Tab);
        QTRY_COMPARE(session.editor.toPlainText(), QString("true"));
    }

    void splitViewDropsResultsWhenThePrimaryEditsAnotherLine() {
        Session session("tr\nother");
        QTRY_VERIFY(session.ready());
        je::CodeEditor split(&session.editor, nullptr);
        auto* link = new je::EditorLsp(&split, &session.manager, session.link);
        split.show();
        split.setFocus();
        split.moveCursor(QTextCursor::Start);
        split.moveCursor(QTextCursor::EndOfLine);
        QTRY_VERIFY(split.hasFocus() && link->supports("completionProvider"));
        auto* chooser = split.findChild<QCompleter*>();
        QVERIFY(chooser);
        QSignalSpy published(chooser->model(), &QAbstractItemModel::modelReset);
        PausedPool pause;
        QTRY_VERIFY(pause.started.available() > 0);
        const int id = request(link, session.client);
        QVERIFY(id >= 0);
        const QJsonArray stale{QJsonObject{{"label", "trust"}}};
        session.client->processMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", stale}});
        session.editor.insertPlainText("!");
        QCOMPARE(split.textCursor().position(), 2);
        QCOMPARE(split.toPlainText(), QString("tr\nother!"));
        link->requestCompletion(true);
        pause.resume.release();
        QTRY_VERIFY(chooser->popup()->isVisible());
        QCOMPARE(published.size(), 1);
        QCOMPARE(chooser->currentCompletion(), QString("true"));
    }

    void closingTheEditorRetiresQueuedWork() {
        auto session = std::make_unique<Session>();
        QTRY_VERIFY(session->ready());
        auto& tasks = je::BackgroundTasks::instance();
        QTRY_VERIFY(tasks.active().isEmpty());
        PausedPool pause;
        QTRY_VERIFY(pause.started.available() > 0);
        QVERIFY(session->submit({QJsonObject{{"label", "true"}}}) >= 0);
        QTRY_COMPARE(tasks.active().size(), 1);
        session.reset();
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 1000);
        pause.resume.release();
    }

    void dismissingLookupReleasesTheModel() {
        Session session;
        QTRY_VERIFY(session.ready());
        QVERIFY(session.submit({QJsonObject{{"label", "true"}}}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QTest::keyClick(session.chooser->popup(), Qt::Key_Escape);
        QTRY_VERIFY(!session.chooser->popup()->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(session.chooser->model()->rowCount(), 0, 1000);
        QVERIFY(session.link->completionWeights().isEmpty());
        QCOMPARE(session.editor.toPlainText(), QString("tr"));
    }

    void textEditUsesUtf16PositionsAndLogsOneLinePerCandidate() {
        const QString original = QString::fromUtf8("🙂 tr");
        Session session(original.toUtf8());
        QTRY_VERIFY(session.ready());
        const auto range = je::toJson(je::LspRange{{0, 3}, {0, 5}});
        const QJsonObject edit{{"range", range}, {"newText", "translated"}};
        const QJsonObject item{{"label", "alias\nname"}, {"sortText", "a\r\nb"}, {"filterText", "xTR"}, {"textEdit", edit}};
        QVERIFY(session.submit({item}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        const auto log = session.link->completionWeights().trimmed();
        QVERIFY(log.contains("filterText=xTR matchAt=1"));
        QVERIFY(!log.contains("translated"));
        QVERIFY(!log.contains(u'\n') && !log.contains(u'\r'));
        QTest::keyClick(session.chooser->popup(), Qt::Key_Return);
        QCOMPARE(session.editor.toPlainText(), QString::fromUtf8("🙂 translated"));
        session.editor.undo();
        QCOMPARE(session.editor.toPlainText(), original);
    }

    void choosingANameAddsItsImportInOneUndoStep() {
        const QString original = "tr";
        Session session(original.toUtf8());
        QTRY_VERIFY(session.ready());
        const auto top = je::toJson(je::LspRange{{0, 0}, {0, 0}});
        const QJsonArray imports{QJsonObject{{"range", top}, {"newText", "import a\n"}},
                                 QJsonObject{{"range", top}, {"newText", "import b\n"}}};
        const QJsonObject item{{"label", "trust"}, {"labelDetails", QJsonObject{{"description", "vault"}}},
                               {"additionalTextEdits", imports}};
        QVERIFY(session.submit({item}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        const auto shown = session.chooser->popup()->model()->index(0, 0).data().toString();
        QVERIFY2(shown.contains("trust vault"), qPrintable(shown));
        QTest::keyClick(session.chooser->popup(), Qt::Key_Return);
        QCOMPARE(session.editor.toPlainText(), QString("import a\nimport b\ntrust"));
        QCOMPARE(session.editor.textCursor().position(), session.editor.toPlainText().size());
        session.editor.undo();
        QCOMPARE(session.editor.toPlainText(), original);
    }

    void anImportOverlappingTheNameChangesNothing() {
        Session session("tr");
        QTRY_VERIFY(session.ready());
        const auto range = je::toJson(je::LspRange{{0, 1}, {0, 2}});
        const QJsonObject item{{"label", "trust"},
                               {"additionalTextEdits", QJsonArray{QJsonObject{{"range", range}, {"newText", "x"}}}}};
        QVERIFY(session.submit({item}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        QTest::keyClick(session.chooser->popup(), Qt::Key_Return);
        QCOMPARE(session.editor.toPlainText(), QString("tr"));
    }

    void anImportResolvedAfterTheChoiceJoinsTheSameUndoStep() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        const auto top = je::toJson(je::LspRange{{0, 0}, {0, 0}});
        const QJsonObject item{{"label", "trust"}, {"data", 1}};
        QJsonObject resolved = item;
        resolved.insert("additionalTextEdits", QJsonArray{QJsonObject{{"range", top}, {"newText", "import vault\n"}}});
        const QJsonObject answers{
            {"capabilities", QJsonObject{{"textDocumentSync", 1}, {"completionProvider", QJsonObject{{"resolveProvider", true}}}}},
            {"textDocument/completion", QJsonArray{item}},
            {"completionItem/resolve", resolved}};
        QFile file(dir.filePath("answers.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(answers).toJson());
        file.close();
        auto settings = je::openSettings();
        const QVariant previous = settings->value("lsp/json");
        settings->setValue("lsp/json", QStringLiteral("\"%1\" \"%2\" \"%3\"").arg(python, QString::fromUtf8(JEDITOR_LSP_FIXTURE), file.fileName()));
        settings->sync();
        const auto restore = qScopeGuard([&] { settings->setValue("lsp/json", previous); });
        Session session("tr");
        QTRY_VERIFY_WITH_TIMEOUT(session.ready(), 30000);
        session.link->requestCompletion(true);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        QTest::keyClick(session.chooser->popup(), Qt::Key_Return);
        QTRY_COMPARE(session.editor.toPlainText(), QString("import vault\ntrust"));
        QCOMPARE(session.editor.textCursor().position(), session.editor.toPlainText().size());
        session.editor.undo();
        QCOMPARE(session.editor.toPlainText(), QString("tr"));
    }

    void editsOutsideTheCaretAndReadOnlyDocumentsAreProtected() {
        Session session("trailer");
        QTRY_VERIFY(session.ready());
        auto cursor = session.editor.textCursor();
        cursor.setPosition(2);
        session.editor.setTextCursor(cursor);
        const auto range = je::toJson(je::LspRange{{0, 3}, {0, 6}});
        const QJsonObject edit{{"range", range}, {"newText", "wrong"}};
        const QJsonObject item{{"label", "true"}, {"textEdit", edit}, {"detail", "private detail"}};
        QVERIFY(session.submit({item}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        QVERIFY(keepEditorActive(&session.editor, session.chooser->popup()));
        const QString log = session.link->completionWeights();
        QVERIFY(!log.contains("private detail") && !log.contains("wrong"));
        QTest::keyClick(session.chooser->popup(), Qt::Key_Return);
        QCOMPARE(session.editor.toPlainText(), QString("trailer"));
        QVERIFY(session.submit({QJsonObject{{"label", "true"}}}) >= 0);
        QTRY_VERIFY(session.chooser->popup()->isVisible());
        session.editor.setReadOnly(true);
        QVERIFY(!session.chooser->popup()->isVisible());
        QCOMPARE(request(session.link, session.client), -1);
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestCompletionUi)
#include "test_completion_ui.moc"
