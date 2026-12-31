#include "core/LspClient.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QSemaphore>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QtTest>

#include <algorithm>

namespace {

constexpr int kTimeoutMs = 10000;

QStringList command(const QString& id) {
    return {qEnvironmentVariable("JEDITOR_TEST_PYTHON"), "-I", "-S", QString::fromUtf8(JEDITOR_LSP_FIXTURE), id};
}

QJsonObject provider(const QString& id, const QJsonArray& markers = {}) {
    return {{"language", "json"}, {"command", QJsonArray::fromStringList(command(id))},
            {"when", QJsonObject{{"projectFiles", markers}}}};
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QJsonObject diagnostic(const QString& label, int line = 0) {
    return {{"message", label}, {"source", label}, {"data", QJsonObject{{"fix", label}}},
            {"range", je::toJson(je::LspRange{{line, 0}, {line, 1}})}};
}

void publish(je::LspClient* client, const QString& path, const QJsonArray& diagnostics, int version = -1) {
    QJsonObject params{{"uri", je::pathToUri(path)}, {"diagnostics", diagnostics}};
    if (version >= 0) {
        params.insert("version", version);
    }
    client->processMessage({{"method", "textDocument/publishDiagnostics"}, {"params", params}});
}

// 固定工作佇列，確定舊請求之後才會產生結果。
// Freeze worker progress so stale results always finish after the next edit or project switch.
struct PausedPool {
    QThreadPool* pool = QThreadPool::globalInstance();
    int original = pool->maxThreadCount();
    QSemaphore started;
    QSemaphore resume;
    QFuture<void> worker;

    PausedPool() {
        pool->setMaxThreadCount(1);
        worker = QtConcurrent::run(pool, [this] {
            started.release();
            resume.tryAcquire(1, kTimeoutMs);
        });
    }
    ~PausedPool() {
        resume.release();
        worker.waitForFinished();
        pool->setMaxThreadCount(original);
    }
};

QStringList messages(const je::CodeEditor& editor) {
    QStringList result;
    for (const auto& diagnostic : editor.diagnostics()) {
        result.append(diagnostic.message);
    }
    return result;
}

QList<QJsonObject> sent(const QSignalSpy& spy, const QString& method) {
    QList<QJsonObject> result;
    for (const auto& event : spy) {
        auto message = event.first().toJsonObject();
        if (message.value("method") == method) {
            result.append(message);
        }
    }
    return result;
}

struct Session {
    QTemporaryDir dir;
    QString path = dir.filePath("document.json");
    je::LspManager manager;
    je::CodeEditor editor;
    je::EditorLsp* owner = nullptr;
    QPointer<je::LspClient> primary;
    QList<QPointer<je::LspClient>> additional;

    ~Session() {
        QList<QPointer<je::LspClient>> active;
        for (auto* client : manager.findChildren<je::LspClient*>()) {
            active.append(client);
        }
        for (auto& client : active) {
            if (client && client->isRunning()) {
                QSignalSpy stopped(client, &je::LspClient::stopped);
                client->stop();
                if (stopped.isEmpty()) {
                    stopped.wait();
                }
            }
        }
    }

    bool open(const QJsonArray& providers) {
        auto argv = command("primary");
        argv[0] = u'"' + argv[0] + u'"';
        argv[3] = u'"' + argv[3] + u'"';
        je::openSettings()->setValue("lsp/json", argv.join(u' '));
        const QJsonObject manifest{{"id", "bundle"}, {"name", "Bundle"}, {"formatVersion", 2},
                                   {"languageServers", providers}};
        if (!QDir(dir.path()).mkpath("bundle") || !writeFile(path, "{}")
            || !writeFile(dir.filePath("bundle/plugin.json"), QJsonDocument(manifest).toJson())) {
            return false;
        }
        auto& registry = je::PluginRegistry::instance();
        registry.scan({je::PluginRegistry::builtInPluginRoot()}, {dir.path()}, {});
        manager.setProjectRoot(dir.path());
        QObject::connect(&manager, &je::LspManager::linterStarted, &manager,
                         [this](const QString&, je::LspClient* client) { additional.append(client); });
        return registry.languageServers().size() == providers.size() && editor.loadFile(path, nullptr);
    }

    void start() {
        owner = new je::EditorLsp(&editor, &manager);
        primary = manager.clientFor("json");
    }

    bool ready(int count) const {
        return primary && primary->isReady() && additional.size() == count &&
               std::all_of(additional.cbegin(), additional.cend(), [](const auto& c) { return c && c->isReady(); });
    }
};

}  // namespace

class TestLspProviders : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        QVERIFY(QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON")));
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void init() {
        je::openSettings()->clear();
    }

    void largeDiagnosticPublicationYieldsToTheEditor() {
        constexpr int kMarkerCount = 1000;
        constexpr int kRowCount = 5000;
        QJsonArray markers;
        for (int i = 0; i < kMarkerCount; ++i) {
            markers.append(QStringLiteral("project%1.json").arg(i));
        }
        Session s;
        QVERIFY(s.open({provider("unmatched", markers)}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(0), kTimeoutMs);
        QJsonArray rows;
        for (int i = 0; i < kRowCount; ++i) {
            rows.append(diagnostic(QString::number(i), i));
        }
        publish(s.primary, s.path, rows);
        QVERIFY(s.editor.diagnostics().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!s.editor.diagnostics().isEmpty(), kTimeoutMs);
        QVERIFY(s.editor.diagnostics().size() < kRowCount);
    }

    void startsEveryApplicableProviderExactlyOnce() {
        Session s;
        QVERIFY(s.open({provider("eslint"), provider("tailwind"), provider("eslint"), provider("primary")}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(2), kTimeoutMs);
    }

    void discoveryUsesWorkersAndDiscardedProjectsCannotStartServers() {
        QTemporaryDir next;
        QVERIFY(next.isValid());
        Session s;
        QVERIFY(s.open({provider("eslint")}));
        {
            PausedPool block;
            QVERIFY(block.started.tryAcquire(1, kTimeoutMs));
            s.start();
            QVERIFY(s.primary);
            QVERIFY(s.additional.isEmpty());
            s.manager.setProjectRoot(next.path());
        }
        auto* replacement = s.manager.clientFor("json");
        QVERIFY(replacement);
        s.manager.discoverExtraServers("json");
        QTRY_VERIFY_WITH_TIMEOUT(replacement->isReady(), kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(s.additional.size(), 1, kTimeoutMs);
        QCOMPARE(s.manager.projectRoot(), next.path());
    }

    void ownerSynchronizesEveryProviderOnceAndSplitsStayPassive() {
        Session s;
        QVERIFY(s.open({provider("eslint"), provider("tailwind")}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(2), kTimeoutMs);
        QSignalSpy incremental(s.additional[0], &je::LspClient::messageSent);
        QSignalSpy full(s.additional[1], &je::LspClient::messageSent);
        je::CodeEditor split(&s.editor);
        je::EditorLsp link(&split, &s.manager, s.owner);
        QVERIFY(sent(incremental, "textDocument/didOpen").isEmpty());
        QVERIFY(sent(full, "textDocument/didOpen").isEmpty());
        split.insertPlainText("x");
        const auto edits = sent(incremental, "textDocument/didChange");
        const auto changes = sent(full, "textDocument/didChange");
        QCOMPARE(edits.size(), 1);
        QCOMPARE(changes.size(), 1);
        auto content = [](const QJsonObject& msg) {
            return msg["params"].toObject()["contentChanges"].toArray().first().toObject();
        };
        QVERIFY(content(edits.first()).contains("range"));
        QCOMPARE(content(edits.first())["text"].toString(), "x");
        QVERIFY(!content(changes.first()).contains("range"));
        QCOMPARE(content(changes.first())["text"].toString(), s.editor.currentText());
        s.editor.setFilePath(s.dir.filePath("renamed.json"));
        for (const auto* spy : {&incremental, &full}) {
            QCOMPARE(sent(*spy, "textDocument/didClose").size(), 1);
            const auto opens = sent(*spy, "textDocument/didOpen");
            QCOMPARE(opens.size(), 1);
            auto document = opens.first()["params"].toObject()["textDocument"].toObject();
            QCOMPARE(document["uri"].toString(), je::pathToUri(s.editor.filePath()));
            QCOMPARE(document["text"].toString(), split.currentText());
        }
    }

    void providerExitAndEmptyPublicationOnlyClearTheirOwnRows() {
        Session s;
        QVERIFY(s.open({provider("eslint"), provider("tailwind")}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(2), kTimeoutMs);
        je::CodeEditor split(&s.editor);
        je::EditorLsp second(&split, &s.manager, s.owner);
        auto* eslint = s.additional[0].data();
        auto* tailwind = s.additional[1].data();
        publish(tailwind, s.path, {diagnostic("tailwind")});
        publish(eslint, s.path, {diagnostic("eslint")});
        publish(s.primary, s.path, {diagnostic("primary")});
        QTRY_COMPARE(messages(split), (QStringList{"primary", "eslint", "tailwind"}));
        QCOMPARE(messages(split), messages(s.editor));
        publish(tailwind, s.path, {});
        QTRY_COMPARE(messages(s.editor), (QStringList{"primary", "eslint"}));
        publish(tailwind, s.path, {diagnostic("again")});
        QTRY_COMPARE(messages(s.editor), (QStringList{"primary", "eslint", "again"}));
        eslint->stop();
        QTRY_COMPARE_WITH_TIMEOUT(messages(split), (QStringList{"primary", "again"}), kTimeoutMs);
        QVERIFY(tailwind->isReady());
        publish(s.primary, s.path, {});
        QTRY_COMPARE(messages(s.editor), (QStringList{"again"}));
        QCOMPARE(s.manager.diagnosedPaths(), (QStringList{s.path}));
        publish(tailwind, s.path, {});
        QTRY_VERIFY(messages(split).isEmpty());
        QVERIFY(s.manager.diagnosedPaths().isEmpty());
    }

    void borrowedDocumentsCannotReuseAnEditorsVersion() {
        Session s;
        QVERIFY(s.open({}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(0), kTimeoutMs);
        s.editor.setFilePath(s.dir.filePath("new.json"));
        const int first = s.primary->lend(s.path, "json", "{}");
        QVERIFY(first > 1);
        const int second = s.primary->lend(s.path, "json", "{}");
        QVERIFY(second > first);
        s.primary->giveBack(s.path);
        s.primary->giveBack(s.path);
        s.editor.setFilePath(s.path);
        QVERIFY(!s.primary->acceptsDiagnostics(s.path, second));
        QVERIFY(s.primary->acceptsDiagnostics(s.path, second + 1));
    }

    // 檢查整個專案的伺服器在分頁關閉後仍會回報那個檔案 / A server that checks the whole project goes on reporting a file after its tab was closed.
    void closedFilesKeepReportingProblems() {
        Session s;
        QVERIFY(s.open({}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(0), kTimeoutMs);
        const auto stored = [&s] {
            QStringList result;
            for (const auto& item : s.manager.diagnostics(s.path)) {
                result.append(item.message);
            }
            return result;
        };
        publish(s.primary, s.path, {diagnostic("open")});
        QTRY_COMPARE(stored(), (QStringList{"open"}));
        s.editor.setFilePath(s.dir.filePath("other.json"));
        QVERIFY(stored().isEmpty());
        publish(s.primary, s.path, {diagnostic("saved")});
        QTRY_COMPARE(stored(), (QStringList{"saved"}));
        // 註明版本的屬於關閉前的內容 / One that states a version belongs to what the file held before it was closed.
        publish(s.primary, s.path, {diagnostic("late")}, 1);
        // 查詢借用檔案時，已知的問題不變 / Lending the file to a query leaves the known problems alone.
        const int borrowed = s.primary->lend(s.path, "json", "{}");
        QVERIFY(borrowed > 1);
        publish(s.primary, s.path, {diagnostic("borrowed")}, borrowed);
        s.primary->giveBack(s.path);
        QTest::qWait(200);
        QCOMPARE(stored(), (QStringList{"saved"}));
        publish(s.primary, s.path, {diagnostic("again")});
        QTRY_COMPARE(stored(), (QStringList{"again"}));
    }

    // VS Code 系的伺服器回傳 file:///d%3A/…，我們送出的是 file:///D:/… / Servers from VS Code answer with file:///d%3A/… where we sent file:///D:/….
    void driveLettersMayBeSpelledDifferently() {
#ifndef Q_OS_WIN
        QSKIP("only Windows has drive letters");
#else
        Session s;
        QVERIFY(s.open({}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(0), kTimeoutMs);
        const QString sent = je::pathToUri(s.path);
        const QString prefix = QStringLiteral("file:///");
        QVERIFY(sent.startsWith(prefix) && sent.at(prefix.size() + 1) == u':');
        const QChar drive = sent.at(prefix.size());
        const QString answered = prefix + (drive.isUpper() ? drive.toLower() : drive.toUpper()) + QStringLiteral("%3A") + sent.mid(prefix.size() + 2);
        const QJsonObject params{{"uri", answered}, {"version", 1}, {"diagnostics", QJsonArray{diagnostic("found")}}};
        s.primary->processMessage({{"method", "textDocument/publishDiagnostics"}, {"params", params}});
        QTRY_COMPARE(messages(s.editor), (QStringList{"found"}));
#endif
    }

    void onlyCurrentDocumentAndLatestBatchMayPublish() {
        Session s;
        QVERIFY(s.open({provider("eslint")}));
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.ready(1), kTimeoutMs);
        auto* extra = s.additional.first().data();
        QSignalSpy changes(&s.manager, &je::LspManager::diagnosticsChanged);
        {
            PausedPool block;
            QVERIFY(block.started.tryAcquire(1, kTimeoutMs));
            publish(extra, s.path, {diagnostic("stale")}, 1);
            publish(s.primary, s.path, {diagnostic("stale")});
            s.editor.insertPlainText("x");
            publish(s.primary, s.path, {diagnostic("obsolete")}, 1);
            publish(extra, s.path, {diagnostic("superseded")}, 2);
            publish(extra, s.path, {diagnostic("latest")}, 2);
            QVERIFY(changes.isEmpty());
        }
        QTRY_COMPARE(messages(s.editor), (QStringList{"latest"}));
        QCOMPARE(changes.size(), 1);
        {
            PausedPool block;
            QVERIFY(block.started.tryAcquire(1, kTimeoutMs));
            publish(extra, s.path, {diagnostic("during rename")});
            s.editor.setFilePath(s.dir.filePath("renamed.json"));
            publish(extra, s.path, {diagnostic("closed")}, 2);
            publish(extra, s.editor.filePath(), {diagnostic("current")});
        }
        QTRY_COMPARE(messages(s.editor), (QStringList{"current"}));
        QVERIFY(s.manager.diagnostics(s.path).isEmpty());
        QCOMPARE(s.manager.diagnosedPaths(), (QStringList{s.editor.filePath()}));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestLspProviders)
#include "test_lsp_providers.moc"
