#include "core/BackgroundTasks.h"
#include "core/LspClient.h"
#include "core/PluginExecution.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"

#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 15000;

struct Session {
    QTemporaryDir dir;
    je::LspManager manager;
    je::CodeEditor editor;
    je::EditorLsp* link = nullptr;
    QPointer<je::LspClient> client;

    Session() {
        QFile file(dir.filePath(QStringLiteral("文字 程式.py")));
        if (!file.open(QIODevice::WriteOnly) || file.write("x=  1\n") != 6) {
            return;
        }
        file.close();
        manager.setProjectRoot(dir.path());
        if (!editor.loadFile(file.fileName(), nullptr)) {
            return;
        }
        link = new je::EditorLsp(&editor, &manager);
        client = manager.clientFor("python");
    }

    ~Session() {
        if (client && client->isRunning()) {
            QSignalSpy stopped(client, &je::LspClient::stopped);
            client->stop();
            if (stopped.isEmpty()) {
                stopped.wait();
            }
        }
    }

    bool ready() const { return client && link && link->supports("documentFormattingProvider"); }

    int submit(const QJsonArray& changes) {
        QSignalSpy sent(client, &je::LspClient::messageSent);
        link->format();
        for (const auto& event : sent) {
            const auto message = event.first().toJsonObject();
            if (message.value("method") == "textDocument/formatting") {
                const int id = message.value("id").toInt(-1);
                client->processMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", changes}});
                return id;
            }
        }
        return -1;
    }
};

QJsonObject change(int from, int to, const QString& replacement) {
    return {{"range", je::toJson(je::LspRange{{0, from}, {0, to}})}, {"newText", replacement}};
}

}  // namespace

class TestEditorFormatting : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        const auto ruff = QStandardPaths::findExecutable("ruff");
        if (ruff.isEmpty()) {
            QSKIP("Install Ruff in the project test environment");
        }
        auto settings = je::openSettings();
        settings->setValue("lsp/python", u'"' + ruff + QStringLiteral("\" server"));
        settings->setValue("linter/python", QStringLiteral("none"));
        settings->sync();
    }

    void realRuffAndLanguageServerBothYieldAndUndo() {
        Session session;
        QTRY_VERIFY_WITH_TIMEOUT(session.ready(), kTimeoutMs);
        const auto before = session.editor.currentText();
        session.link->formatWithRuff();
        QCOMPARE(session.editor.currentText(), before);
        QTRY_COMPARE_WITH_TIMEOUT(session.editor.currentText(), QString("x = 1\n"), kTimeoutMs);
        session.editor.undo();
        QCOMPARE(session.editor.currentText(), before);
        session.link->format();
        QCOMPARE(session.editor.currentText(), before);
        QTRY_COMPARE_WITH_TIMEOUT(session.editor.currentText(), QString("x = 1\n"), kTimeoutMs);
        session.editor.undo();
        QCOMPARE(session.editor.currentText(), before);
    }

    void formattingReportsItsEndForSaveActions() {
        Session session;
        QVERIFY(session.link);
        QVERIFY(session.link->canFormat());
        QSignalSpy finished(session.link, &je::EditorLsp::formattingFinished);
        session.link->formatWithRuff();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toBool(), true);
        QCOMPARE(session.editor.currentText(), QString("x = 1\n"));
        // 已經排好時也會結束，只是沒有變更 / An already formatted file still ends, without a change.
        session.link->formatWithRuff();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, kTimeoutMs);
        QCOMPARE(finished.last().first().toBool(), false);
        // 唯讀時立刻結束 / A read-only editor ends at once.
        session.editor.setReadOnly(true);
        session.link->formatWithRuff();
        QCOMPARE(finished.size(), 3);
        QCOMPARE(finished.last().first().toBool(), false);
    }

    void splitViewEditCancelsServerRequest() {
        Session session;
        QTRY_VERIFY_WITH_TIMEOUT(session.ready(), kTimeoutMs);
        je::CodeEditor split(&session.editor);
        je::EditorLsp second(&split, &session.manager, session.link);
        QVERIFY(second.supports("documentFormattingProvider"));
        QSignalSpy sent(session.client, &je::LspClient::messageSent);
        second.format();
        session.editor.insertPlainText("#");
        bool cancelled = false;
        for (const auto& event : sent) {
            cancelled |= event.first().toJsonObject().value("method") == "$/cancelRequest";
        }
        QVERIFY(cancelled);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QCOMPARE(split.currentText(), QString("#x=  1\n"));
    }

    void invalidOrOverlappingEditsLeaveEveryLineUnchanged() {
        Session session;
        QTRY_VERIFY_WITH_TIMEOUT(session.ready(), kTimeoutMs);
        const auto before = session.editor.currentText();
        const QList<QJsonArray> invalid{
            {change(0, 2, "a"), change(1, 4, "b")},
            {change(0, 1, "a"), change(0, 99, "b")},
            {change(0, 1, "a"), QJsonObject{{"newText", "missing range"}}},
        };
        QSignalSpy rejected(session.link, &je::EditorLsp::message);
        for (const auto& edits : invalid) {
            QVERIFY(session.submit(edits) >= 0);
            QTRY_VERIFY(!rejected.isEmpty());
            rejected.clear();
            QCOMPARE(session.editor.currentText(), before);
            QVERIFY(!session.editor.document()->isModified());
        }
        QVERIFY(session.submit({change(4, 5, "3"), change(0, 1, "a")}) >= 0);
        QCOMPARE(session.editor.currentText(), before);
        QTRY_COMPARE(session.editor.currentText(), QString("a=  3\n"));
        session.editor.undo();
        QCOMPARE(session.editor.currentText(), before);
    }

    void cancelledCommandCannotWriteEvenIfProcessHasAlreadyExited() {
        Session session;
        QTRY_VERIFY_WITH_TIMEOUT(session.ready(), kTimeoutMs);
        session.link->formatWithRuff();
        auto& tasks = je::BackgroundTasks::instance();
        QVERIFY(!tasks.active().isEmpty());
        tasks.cancel(tasks.active().constLast().id);
        QVERIFY(je::pluginCommandPool()->waitForDone(kTimeoutMs));
        QCoreApplication::processEvents();
        QCOMPARE(session.editor.currentText(), QString("x=  1\n"));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestEditorFormatting)
#include "test_editor_formatting.moc"
