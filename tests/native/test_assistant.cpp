#include "core/AgentTools.h"
#include "core/AnsiText.h"
#include "core/AssistantBackends.h"
#include "core/ClaudeChat.h"
#include "core/ClaudeModels.h"
#include "core/LocalModel.h"
#include "core/OpenAiChat.h"
#include "ui/AiCompletion.h"
#include "ui/AssistantPanel.h"
#include "ui/CodeEditor.h"
#include "ui/InlineSuggestion.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QMenu>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTextBrowser>
#include <QTextCursor>
#include <QToolButton>
#include <QtTest>

namespace {

// 替身 curl：檢查請求與憑證，再用 SSE 回答，內容包含 thinking 簽章與文字
// A stand-in curl: checks the request and credential, then answers over SSE with a thinking signature and text.
const char* const kFakeCurl =
    "import json, os, sys\n"
    "body = json.loads(sys.stdin.read())\n"
    "ok = os.environ.get('JE_CLAUDE_CREDENTIAL') == 'test-key' and 'test-key' not in ' '.join(sys.argv)\n"
    "turns = len(body['messages'])\n"
    "signed = any(b.get('signature') == 'sig' for m in body['messages'] for b in m['content'] if isinstance(b, dict))\n"
    "def send(event, data):\n"
    "    sys.stdout.write('event: %s\\ndata: %s\\n\\n' % (event, json.dumps(data)))\n"
    "send('message_start', {'type': 'message_start', 'message': {'id': 'msg_1'}})\n"
    "send('content_block_start', {'type': 'content_block_start', 'index': 0, 'content_block': {'type': 'thinking', 'thinking': ''}})\n"
    "send('content_block_delta', {'type': 'content_block_delta', 'index': 0, 'delta': {'type': 'signature_delta', 'signature': 'sig'}})\n"
    "send('content_block_stop', {'type': 'content_block_stop', 'index': 0})\n"
    "send('content_block_start', {'type': 'content_block_start', 'index': 1, 'content_block': {'type': 'text', 'text': ''}})\n"
    "text = 'model=%s turns=%d credential=%s signed=%s' % (body['model'], turns, ok, signed)\n"
    "for part in (text[:10], text[10:]):\n"
    "    send('content_block_delta', {'type': 'content_block_delta', 'index': 1, 'delta': {'type': 'text_delta', 'text': part}})\n"
    "send('message_delta', {'type': 'message_delta', 'delta': {'stop_reason': 'end_turn'}})\n"
    "send('message_stop', {'type': 'message_stop'})\n";

// 替身 OpenAI 相容伺服器：回報模型、使用者輪數與是否拿到金鑰，答案分在兩個 data 行
// A stand-in OpenAI-compatible server: reports the model, the user turns and whether it got a key, in two data lines.
const char* const kFakeOpenAi =
    "import json, os, sys\n"
    "body = json.loads(sys.stdin.read())\n"
    "users = sum(1 for m in body['messages'] if m['role'] == 'user')\n"
    "key = 'JE_OPENAI_CREDENTIAL' in os.environ or 'sk-test' in ' '.join(sys.argv)\n"
    "text = 'model=%s users=%d key=%s stream=%s' % (body['model'], users, key, body['stream'])\n"
    "for part in (text[:8], text[8:]):\n"
    "    sys.stdout.write('data: %s\\n\\n' % json.dumps({'choices': [{'delta': {'content': part}}]}))\n"
    "sys.stdout.write('data: [DONE]\\n\\n')\n";

// 輪詢不該出現的確認視窗的間隔 / How often to look for an approval dialog that should not appear.
constexpr int kDialogPollMs = 50;

QPushButton* button(QWidget& panel, const QString& text) {
    for (auto* candidate : panel.findChildren<QPushButton*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

}  // namespace

class TestAssistant : public QObject {
    Q_OBJECT

private slots:
    void requestUsesTheCurrentDefaultsAndKeepsTheCredentialOut() {
        const QJsonObject body = QJsonDocument::fromJson(je::claudeRequestBody({.model = je::savedClaudeModel(), .system = "system"}, {{"user", QJsonArray{QJsonObject{{"type", "text"}, {"text", "hi"}}}}})).object();
        QCOMPARE(body.value("model").toString(), QString("claude-opus-5-5"));
        QVERIFY(body.value("stream").toBool());
        QCOMPARE(body.value("fallbacks").toString(), QString("default"));
        QCOMPARE(body.value("output_config").toObject().value("effort").toString(), QString("high"));
        QVERIFY(!body.contains("thinking"));
        QCOMPARE(body.value("messages").toArray().size(), 1);
        const QStringList apiKey = je::claudeCurlArguments(false);
        QVERIFY(apiKey.contains("x-api-key: {{JE_CLAUDE_CREDENTIAL}}"));
        QVERIFY(apiKey.contains("anthropic-beta: server-side-fallback-2026-07-01"));
        QVERIFY(je::claudeCurlArguments(true).contains("Authorization: Bearer {{JE_CLAUDE_CREDENTIAL}}"));
    }

    void theModelIsChosenInSettings() {
        const auto restore = qScopeGuard([] { je::saveClaudeModel(je::kDefaultClaudeModel); });
        QCOMPARE(je::savedClaudeModel(), QString("claude-opus-5-5"));
        je::saveClaudeModel("claude-haiku-5-5");
        QCOMPARE(je::savedClaudeModel(), QString("claude-haiku-5-5"));
        // 不合法的代號不存，回到預設 / An invalid ID is not kept; the default returns.
        for (const auto* bad : {"", "two words", "UPPER", "a\"b", "-x", "a\nb"}) {
            je::saveClaudeModel(bad);
            QCOMPARE(je::savedClaudeModel(), QString("claude-opus-5-5"));
        }
        const auto sendsFallbacks = [](const QString& model) {
            return QJsonDocument::fromJson(je::claudeRequestBody({.model = model}, {})).object().contains("fallbacks");
        };
        QVERIFY(sendsFallbacks("claude-opus-5-6"));
        QVERIFY(!sendsFallbacks("claude-haiku-5-5"));
        QVERIFY(!sendsFallbacks("claude-something-new"));
    }

    void onlyValidBlocksAreSentBack() {
        const auto block = [](const char* type, const char* id) { return QJsonObject{{"type", type}, {"id", id}}; };
        const auto ids = [](const QJsonArray& content) {
            QStringList out;
            for (const auto& value : content) {
                out.append(value.toObject().value("id").toString());
            }
            return out.join(',');
        };
        const QJsonArray plain{block("thinking", "1"), block("text", "2"), block("tool_use", "3")};
        QCOMPARE(ids(je::replayableContent(plain)), QString("1,2,3"));
        // 備援模型接手前的思考與工具呼叫作廢，文字與接手點留著
        // Thinking and tool calls from before the fallback are void; the text and the boundary stay.
        const QJsonArray rescued{block("thinking", "1"), block("text", "2"), block("tool_use", "3"), block("fallback", "4"),
                                 block("thinking", "5"), block("tool_use", "6")};
        QCOMPARE(ids(je::replayableContent(rescued)), QString("2,4,5,6"));
        const QList<je::ChatTurn> turns = je::withoutThinking(
            {{"user", {block("text", "q")}}, {"assistant", plain}, {"assistant", {block("redacted_thinking", "r")}}});
        QCOMPARE(turns.size(), 2);
        QCOMPARE(ids(turns.at(1).content), QString("2,3"));
    }

    void streamRebuildsBlocksAcrossSplitChunks() {
        const QByteArray sse = "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,"
                               "\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
                               "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,"
                               "\"delta\":{\"type\":\"signature_delta\",\"signature\":\"abc\"}}\n\n"
                               "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,"
                               "\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                               "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,"
                               "\"delta\":{\"type\":\"text_delta\",\"text\":\"Hel\"}}\n\n"
                               "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,"
                               "\"delta\":{\"type\":\"text_delta\",\"text\":\"lo\"}}\r\n\r\n"
                               "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"}}\n\n"
                               "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
        je::ClaudeStream stream;
        for (qsizetype i = 0; i < sse.size(); i += 7) {
            stream.feed(sse.mid(i, 7));
        }
        stream.finish();
        QVERIFY(stream.error().isEmpty());
        QVERIFY(stream.complete());
        QCOMPARE(stream.takeText(), QString("Hello"));
        QCOMPARE(stream.stopReason(), QString("end_turn"));
        QCOMPARE(stream.content().at(0).toObject().value("signature").toString(), QString("abc"));
        QCOMPARE(stream.content().at(1).toObject().value("text").toString(), QString("Hello"));
        je::ClaudeStream failed;
        failed.feed("{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}");
        failed.finish();
        QCOMPARE(failed.error(), QString("invalid x-api-key"));
        je::ClaudeStream cut;
        cut.feed("event: message_start\ndata: {\"type\":\"message_start\"}\n\n");
        cut.finish();
        QVERIFY(!cut.error().isEmpty());
    }

    void toolInputsStreamAndValidate() {
        const QByteArray sse = "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,"
                               "\"content_block\":{\"type\":\"tool_use\",\"id\":\"t1\",\"name\":\"read_file\",\"input\":{}}}\n\n"
                               "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,"
                               "\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"path\\\": \\\"a\"}}\n\n"
                               "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,"
                               "\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\".py\\\"}\"}}\n\n"
                               "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                               "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,"
                               "\"content_block\":{\"type\":\"tool_use\",\"id\":\"t2\",\"name\":\"read_file\",\"input\":{}}}\n\n"
                               "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,"
                               "\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"pa\"}}\n\n"
                               "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"max_tokens\"}}\n\n"
                               "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
        je::ClaudeStream stream;
        stream.feed(sse);
        stream.finish();
        QCOMPARE(stream.content().at(0).toObject().value("input").toObject().value("path").toString(), QString("a.py"));
        QVERIFY(stream.toolInputValid("t1"));
        QVERIFY(!stream.toolInputValid("t2"));

        const QJsonArray tools = je::agentToolDefinitions();
        QStringList names;
        for (const auto& tool : tools) {
            names.append(tool.toObject().value("name").toString());
            QVERIFY(tool.toObject().value("eager_input_streaming").toBool());
        }
        QCOMPARE(names, (QStringList{"read_file", "list_files", "search_text", "edit_file", "create_file"}));
        const QJsonObject body = QJsonDocument::fromJson(je::claudeRequestBody({.model = "m", .system = "s", .maxTokens = 100, .tools = tools}, {})).object();
        QCOMPARE(body.value("tools").toArray().size(), 5);
        QVERIFY(!QJsonDocument::fromJson(je::claudeRequestBody({.model = "m", .system = "s"}, {})).object().contains("tools"));
        QVERIFY(je::validateAgentInput("edit_file", {{"path", "a.py"}, {"old_text", "x"}, {"new_text", "y"}}).isEmpty());
        QVERIFY(!je::validateAgentInput("edit_file", {{"path", "a.py"}, {"old_text", "x"}}).isEmpty());
        QVERIFY(!je::validateAgentInput("edit_file", {{"path", 3}, {"old_text", "x"}, {"new_text", "y"}}).isEmpty());
        QVERIFY(!je::validateAgentInput("read_file", {{"path", "a.py"}, {"extra", "x"}}).isEmpty());
        QVERIFY(!je::validateAgentInput("delete_everything", {}).isEmpty());
        QString error;
        QCOMPARE(*je::applyAgentEdit("a = 1\nb = 2\n", "b = 2", "b = 3", &error), QString("a = 1\nb = 3\n"));
        QVERIFY(!je::applyAgentEdit("x x", "x", "y", &error));
        QVERIFY(!je::applyAgentEdit("abc", "zzz", "y", &error));
    }

    void agentModeRunsToolsAndSendsResultsBack() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        // 替身 curl：第一輪要求讀檔，第二輪確認收到工具結果後回答 / A stand-in curl: the first round asks to read a file,
        // the second answers after checking the tool result arrived.
        const QString fake = QStringLiteral(
            "import json, sys\n"
            "body = json.loads(sys.stdin.read())\n"
            "def send(e, d): sys.stdout.write('event: %s\\ndata: %s\\n\\n' % (e, json.dumps(d)))\n"
            "last = body['messages'][-1]['content']\n"
            "results = [b for b in last if isinstance(b, dict) and b.get('type') == 'tool_result']\n"
            "if not results:\n"
            "    send('content_block_start', {'type': 'content_block_start', 'index': 0, 'content_block': {'type': 'tool_use', 'id': 'call1', 'name': 'read_file', 'input': {}}})\n"
            "    send('content_block_delta', {'type': 'content_block_delta', 'index': 0, 'delta': {'type': 'input_json_delta', 'partial_json': json.dumps({'path': 'main.py'})}})\n"
            "    send('content_block_stop', {'type': 'content_block_stop', 'index': 0})\n"
            "    send('message_delta', {'type': 'message_delta', 'delta': {'stop_reason': 'tool_use'}})\n"
            "else:\n"
            "    tools = len(body.get('tools', []))\n"
            "    text = 'got=%s id=%s tools=%d' % (results[0]['content'], results[0]['tool_use_id'], tools)\n"
            "    send('content_block_start', {'type': 'content_block_start', 'index': 0, 'content_block': {'type': 'text', 'text': ''}})\n"
            "    send('content_block_delta', {'type': 'content_block_delta', 'index': 0, 'delta': {'type': 'text_delta', 'text': text}})\n"
            "    send('message_delta', {'type': 'message_delta', 'delta': {'stop_reason': 'end_turn'}})\n"
            "send('message_stop', {'type': 'message_stop'})\n");
        qputenv("ANTHROPIC_API_KEY", "test-key");
        je::AssistantPanel panel([] { return je::AssistantPanel::Context{}; }, {python, "-c", fake});
        QStringList calls;
        panel.setToolRunner([&calls](const QString& name, const QJsonObject& input, std::function<void(const QString&, bool)> done) {
            calls.append(name + ":" + input.value("path").toString());
            done("print(1)", false);
        });
        auto* agent = panel.findChild<QCheckBox*>();
        for (auto* box : panel.findChildren<QCheckBox*>()) {
            if (box->text().startsWith("Agent mode")) {
                agent = box;
            }
        }
        agent->setChecked(true);
        auto* transcript = panel.findChild<QTextBrowser*>();
        panel.send("Read main.py");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("got=print(1) id=call1 tools=5"), 15000);
        QCOMPARE(calls, QStringList{"read_file:main.py"});
        QTRY_VERIFY(button(panel, "Send")->isEnabled());
        qunsetenv("ANTHROPIC_API_KEY");
    }

    void agentEditsNeedApprovalAndStayInTheProject() {
        QTemporaryDir project;
        QFile main(project.filePath("main.py"));
        QVERIFY(main.open(QIODevice::WriteOnly) && main.write("x = 1\n") > 0);
        main.close();
        const QString original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        QString reply;
        bool failed = false;
        const auto done = [&reply, &failed](const QString& text, bool error) {
            reply = text;
            failed = error;
        };
        // 確認視窗一定會被關掉：答錯或不該出現時記下來讓測試失敗，而不是卡在 exec() 裡
        // The approval dialog is always closed: a wrong or unexpected one is recorded so the test fails instead of
        // hanging inside exec().
        bool unexpectedDialog = false;
        const auto closeModal = [&unexpectedDialog](bool apply, bool expected) {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            unexpectedDialog = unexpectedDialog || !expected || dialog->objectName() != "agentEditApproval";
            if (apply && expected) {
                dialog->accept();
            } else {
                dialog->reject();
            }
        };
        const auto answer = [closeModal](bool apply) {
            QTimer::singleShot(0, [closeModal, apply] { closeModal(apply, true); });
        };
        answer(false);
        window.runAgentTool("edit_file", {{"path", "main.py"}, {"old_text", "x = 1"}, {"new_text", "x = 2"}}, done);
        QVERIFY(failed && reply.contains("declined"));
        answer(true);
        window.runAgentTool("edit_file", {{"path", "main.py"}, {"old_text", "x = 1"}, {"new_text", "x = 2"}}, done);
        QVERIFY2(!failed, qPrintable(reply));
        QVERIFY(window.openFile(project.filePath("main.py"))->toPlainText().startsWith("x = 2"));
        // 讀取工具看得到還沒存檔的修改 / The read tool sees the unsaved change.
        window.runAgentTool("read_file", {{"path", "main.py"}}, done);
        QTRY_VERIFY(reply.contains("x = 2"));
        // QDir::rootPath() 讓絕對路徑在各平台都成立（Windows 的 C:/、Linux 的 /）
        // QDir::rootPath() keeps the absolute path absolute on every platform (C:/ on Windows, / on Linux).
        const QString outside = QDir::rootPath() + "Windows/evil.py";
        QTimer rejectUnexpected;
        QObject::connect(&rejectUnexpected, &QTimer::timeout, &rejectUnexpected, [closeModal] { closeModal(false, false); });
        rejectUnexpected.start(kDialogPollMs);
        for (const QString& path : {QString(".git/hooks/pre-commit"), QString("../outside.py"), outside}) {
            window.runAgentTool("create_file", {{"path", path}, {"content", "boom"}}, done);
            QVERIFY2(failed, qPrintable(path));
        }
        rejectUnexpected.stop();
        QVERIFY(!unexpectedDialog);
        answer(true);
        window.runAgentTool("create_file", {{"path", "pkg/new.py"}, {"content", "y = 3\n"}}, done);
        QTRY_VERIFY(QFile::exists(project.filePath("pkg/new.py")));
        QTRY_VERIFY(!failed && reply.startsWith("Created"));
        rejectUnexpected.start(kDialogPollMs);
        window.runAgentTool("create_file", {{"path", "pkg/new.py"}, {"content", "again"}}, done);
        QVERIFY(failed);
        QVERIFY(!unexpectedDialog);
    }

    void localCompletionLearnsFromTheProject() {
        QTemporaryDir project;
        for (const char* name : {"a.py", "b.py"}) {
            QFile file(project.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("import logging\nlogger = logging.getLogger(__name__)\n");
        }
        QFile target(project.filePath("c.py"));
        QVERIFY(target.open(QIODevice::WriteOnly) && target.write("import logging\n") > 0);
        target.close();
        const QString original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        je::CodeEditor* editor = window.openFile(project.filePath("c.py"));
        QVERIFY(editor);
        QTextCursor cursor = editor->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("logger = logging.");
        editor->setTextCursor(cursor);
        QAction* complete = nullptr;
        for (auto* action : window.findChildren<QAction*>()) {
            if (action->text().remove(u'&') == "Complete Line Locally") {
                complete = action;
            }
        }
        QVERIFY(complete);
        // 第一次先學（檔案索引好之後），學完自動補 / The first use learns (once the file index is ready), then completes.
        auto* suggestion = je::InlineSuggestion::of(editor);
        QTRY_VERIFY_WITH_TIMEOUT((complete->trigger(), suggestion->text() == "getLogger(__name__)"), 15000);
        QVERIFY(editor->toPlainText().endsWith("logging."));
        suggestion->accept();
        QVERIFY(editor->toPlainText().endsWith("logging.getLogger(__name__)"));
    }

    void localModelRequestsStayOnThisComputer() {
        for (const auto* url : {"http://127.0.0.1:11434", "http://localhost:8080/", "http://[::1]:1234", "https://127.0.0.2:9000"}) {
            QVERIFY2(je::localModelUrlAllowed(url), url);
        }
        for (const auto* url : {"http://192.168.1.5:11434", "http://example.com", "http://127.0.0.1.example.com", "ftp://127.0.0.1",
                                "http://user:pw@127.0.0.1", "http://127.0.0.1/?x=1", "not a url"}) {
            QVERIFY2(!je::localModelUrlAllowed(url), url);
        }
        je::LocalModelConfig ollama;
        ollama.model = "qwen2.5-coder:1.5b";
        QVERIFY(ollama.problem().isEmpty());
        QCOMPARE(ollama.endpoint(), QString("http://127.0.0.1:11434/api/generate"));
        const QJsonObject body = QJsonDocument::fromJson(je::localCompletionBody(ollama, "def f(", ")\n")).object();
        QCOMPARE(body.value("prompt").toString(), QString("def f("));
        QCOMPARE(body.value("suffix").toString(), QString(")\n"));
        QVERIFY(!body.value("stream").toBool());
        QCOMPARE(body.value("options").toObject().value("stop").toArray().first().toString(), QString("\n"));
        QString error;
        QCOMPARE(*je::parseLocalCompletion(ollama, R"({"response":"x, y","done":true})", &error), QString("x, y"));
        QVERIFY(!je::parseLocalCompletion(ollama, R"({"error":"model not found"})", &error));
        QCOMPARE(error, QString("model not found"));
        QVERIFY(!je::parseLocalCompletion(ollama, "", &error));

        je::LocalModelConfig openai{je::LocalModelConfig::Kind::OpenAiCompatible, "http://localhost:8080/", "local"};
        QCOMPARE(openai.endpoint(), QString("http://localhost:8080/v1/completions"));
        QCOMPARE(QJsonDocument::fromJson(je::localCompletionBody(openai, "a", "b")).object().value("max_tokens").toInt(), 128);
        QCOMPARE(*je::parseLocalCompletion(openai, R"({"choices":[{"text":"pass"}]})", &error), QString("pass"));
        QVERIFY(!je::parseLocalCompletion(openai, R"({"error":{"message":"busy"}})", &error));
        QCOMPARE(error, QString("busy"));
        QVERIFY(je::localCompletionCurlArguments(openai).contains("--noproxy"));
        openai.url = "http://10.0.0.1:8080";
        QVERIFY(!openai.problem().isEmpty());
    }

    void cliBackendsBuildSafeInvocations() {
        const auto& backends = je::assistantBackends();
        QStringList ids;
        for (const auto& backend : backends) {
            ids.append(backend.id);
        }
        QCOMPARE(ids, QStringList({"api", "openai", "claude", "codex", "gemini", "agy", "custom"}));
        QCOMPARE(je::assistantBackend("nonsense").id, QString("api"));
        QVERIFY(je::batchSafeArgument("-p"));
        QVERIFY(!je::batchSafeArgument("a & del x"));
        QVERIFY(!je::batchSafeArgument("100%"));
        QVERIFY(!je::batchSafeArgument("line\nbreak"));

        QTemporaryDir bin;
        QVERIFY(bin.isValid());
#ifdef Q_OS_WIN
        QFile tool(bin.filePath("fakeai.cmd"));
        QVERIFY(tool.open(QIODevice::WriteOnly));
        tool.write("@echo off\r\n");
        tool.close();
#else
        QFile tool(bin.filePath("fakeai"));
        QVERIFY(tool.open(QIODevice::WriteOnly));
        tool.write("#!/bin/sh\n");
        tool.close();
        QVERIFY(tool.setPermissions(tool.permissions() | QFileDevice::ExeOwner));
#endif
        QProcessEnvironment environment;
        environment.insert("PATH", QDir::toNativeSeparators(bin.path()));
        auto invocation = je::assistantInvocation("fakeai -p {prompt}", "plain question", environment, {});
        QVERIFY2(invocation.problem.isEmpty(), qPrintable(invocation.problem));
        QVERIFY(!invocation.promptOnStdin);
        QCOMPARE(invocation.arguments, QStringList({"-p", "plain question"}));
        // 批次檔經過 cmd.exe：問題裡有 & 就拒絕 / A batch file goes through cmd.exe, so a question with & is refused.
        invocation = je::assistantInvocation("fakeai -p {prompt}", "a & b", environment, {});
#ifdef Q_OS_WIN
        QVERIFY(!invocation.problem.isEmpty());
#else
        // 沒有 cmd.exe，參數原樣交給程式 / No cmd.exe, so the argument reaches the program as is.
        QVERIFY(invocation.problem.isEmpty());
#endif
        invocation = je::assistantInvocation("fakeai exec -", "a & b", environment, {});
        QVERIFY(invocation.problem.isEmpty());
        QVERIFY(invocation.promptOnStdin);
        invocation = je::assistantInvocation("fakeai -p {prompt}", QString(je::kMaxArgumentPrompt + 1, u'x'), environment, {});
        QVERIFY(!invocation.problem.isEmpty());
        // 專案裡的同名程式不能被選中 / A same-named program inside the project is never chosen.
        QVERIFY(je::findAssistantProgram("fakeai", environment, bin.path()).isEmpty());
        QVERIFY(!je::assistantInvocation("missingtool -p", "q", environment, {}).problem.isEmpty());

        const QString prompt = je::cliConversationPrompt({{"first?", "one"}}, "second?");
        QVERIFY(prompt.contains("User: first?") && prompt.contains("Assistant: one") && prompt.endsWith("second?"));
        QCOMPARE(je::cliConversationPrompt({}, "only"), QString("only"));
        je::AnsiParser parser;
        QCOMPARE(je::cliPlainText(parser, "\x1b[31mred\x1b[0m\r\n"), QString("red\n"));
    }

    void panelRunsTheChosenCommandLineTool() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile script(dir.filePath("fake_cli.py"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        // 替身命令列工具：回報收到的對話輪數與工作目錄 / A stand-in CLI: reports the turns it received and its folder.
        script.write("import os, sys\n"
                     "text = sys.stdin.read()\n"
                     "sys.stdout.write('\\x1b[32mturns=%d cwd=%s\\x1b[0m\\n' % (text.count('User: ') + 1, "
                     "os.path.basename(os.getcwd())))\n");
        script.close();
        const QString root = dir.path();
        je::saveAssistantCommand("custom", QStringLiteral("\"%1\" \"%2\"").arg(python, script.fileName()));
        je::AssistantPanel panel([root] { return je::AssistantPanel::Context{{}, {}, {}, root}; });
        panel.setBackend("custom");
        QCOMPARE(panel.backend(), QString("custom"));
        auto* transcript = panel.findChild<QTextBrowser*>();
        const QString folder = QFileInfo(root).fileName();
        panel.send("Hello?");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("turns=1 cwd=" + folder), 15000);
        QTRY_VERIFY(button(panel, "Send")->isEnabled());
        panel.send("Again?");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("turns=2 cwd=" + folder), 15000);
        QVERIFY(!transcript->toPlainText().contains("\x1b"));
        je::saveAssistantCommand("custom", {});
        panel.setBackend("api");
    }

    void panelStreamsAnswersAndSendsHistoryBack() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        qputenv("ANTHROPIC_API_KEY", "test-key");
        je::AssistantPanel panel([] { return je::AssistantPanel::Context{"C:/p/main.py", "print(1)", {}}; }, {python, "-c", kFakeCurl});
        auto* transcript = panel.findChild<QTextBrowser*>();
        panel.send("What does this do?");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("turns=1 credential=True signed=False"), 15000);
        QVERIFY(transcript->toPlainText().contains("model=claude-opus-5-5"));
        QTRY_VERIFY(button(panel, "Send")->isEnabled());
        panel.send("And now?");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("turns=3 credential=True signed=True"), 15000);
        panel.newChat();
        QVERIFY(transcript->toPlainText().isEmpty());
        qunsetenv("ANTHROPIC_API_KEY");
    }

    void changingTheModelOrModeKeepsTheChatValid() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const auto restore = qScopeGuard([] {
            je::saveClaudeModel(je::kDefaultClaudeModel);
            qunsetenv("ANTHROPIC_API_KEY");
        });
        qputenv("ANTHROPIC_API_KEY", "test-key");
        je::AssistantPanel panel([] { return je::AssistantPanel::Context{}; }, {python, "-c", kFakeCurl});
        panel.setToolRunner([](const QString&, const QJsonObject&, const std::function<void(const QString&, bool)>& done) { done({}, false); });
        auto* transcript = panel.findChild<QTextBrowser*>();
        auto* backends = panel.findChild<QComboBox*>();
        QCOMPARE(backends->currentText(), QString("Claude API (claude-opus-5-5)"));
        const auto ask = [&](const QString& answer) {
            panel.send("Hello");
            return QTest::qWaitFor([&] { return transcript->toPlainText().contains(answer) && button(panel, "Send")->isEnabled(); }, 15000);
        };
        QVERIFY(ask("model=claude-opus-5-5 turns=1 credential=True signed=False"));
        for (auto* tool : panel.findChildren<QToolButton*>()) {
            if (tool->toolTip() == "Choose the Claude model") {
                tool->click();
            }
        }
        auto* menu = panel.findChild<QMenu*>();
        QVERIFY(menu);
        QCOMPARE(menu->actions().size(), je::claudeModels().size() + 2);
        for (auto* action : menu->actions()) {
            QCOMPARE(action->isChecked(), action->text().contains("claude-opus-5-5"));
        }
        for (auto* action : menu->actions()) {
            if (action->text().contains("claude-sonnet-5-6")) {
                action->trigger();
                break;
            }
        }
        menu->close();
        QCOMPARE(backends->currentText(), QString("Claude API (claude-sonnet-5-6)"));
        // 換模型保留對話與思考；換模式會改掉前綴，所以思考要拿掉
        // A new model keeps the chat and its thinking; a new mode changes the prefix, so the thinking goes.
        QVERIFY(ask("model=claude-sonnet-5-6 turns=3 credential=True signed=True"));
        for (auto* box : panel.findChildren<QCheckBox*>()) {
            if (box->text().startsWith("Agent mode")) {
                box->setChecked(true);
            }
        }
        QVERIFY(ask("model=claude-sonnet-5-6 turns=5 credential=True signed=False"));
        QVERIFY(ask("model=claude-sonnet-5-6 turns=7 credential=True signed=True"));
    }

    void openAiRequestsAndStreamsAreBuiltSafely() {
        const QJsonObject body = QJsonDocument::fromJson(je::openAiRequestBody("m", "sys", {{"q1", "a1"}}, "q2")).object();
        QCOMPARE(body.value("model").toString(), QString("m"));
        QVERIFY(body.value("stream").toBool());
        const QJsonArray messages = body.value("messages").toArray();
        QCOMPARE(messages.size(), 4);
        QCOMPARE(messages.at(0).toObject().value("role").toString(), QString("system"));
        QCOMPARE(messages.at(3).toObject().value("content").toString(), QString("q2"));
        QCOMPARE(je::openAiChatUrl("http://localhost:11434/v1/"), QString("http://localhost:11434/v1/chat/completions"));
        QVERIFY(je::openAiChatUrl("ftp://example.com/v1").isEmpty());
        QVERIFY(je::openAiChatUrl("https://user:secret@example.com/v1").isEmpty());
        QVERIFY(je::openAiSendsKey("https://api.openai.com/v1/chat/completions"));
        QVERIFY(!je::openAiSendsKey("http://localhost:11434/v1/chat/completions"));
        // 金鑰只經環境變數，命令列只有變數名稱 / The key goes through the environment; the command line names the variable.
        QVERIFY(je::openAiCurlArguments("https://x/v1/chat/completions", true).join(' ').contains("{{JE_OPENAI_CREDENTIAL}}"));
        QVERIFY(!je::openAiCurlArguments("http://x/v1/chat/completions", false).join(' ').contains("Authorization"));

        je::OpenAiStream stream;
        stream.feed("data: {\"choices\":[{\"delta\":{\"content\":\"Hel");
        QVERIFY(stream.takeText().isEmpty());
        stream.feed("lo\"}}]}\r\n\r\ndata: {\"choices\":[]}\n\ndata: [DONE]\n\n");
        stream.finish();
        QCOMPARE(stream.takeText(), QString("Hello"));
        QVERIFY(stream.complete() && stream.error().isEmpty());
        je::OpenAiStream refused;
        refused.feed("{\n  \"error\": {\"message\": \"Invalid API key\"}\n}\n");
        refused.finish();
        QCOMPARE(refused.error(), QString("Invalid API key"));
        je::OpenAiStream cut;
        cut.feed("data: {\"choices\":[{\"delta\":{\"content\":\"x\"}}]}\n\n");
        cut.finish();
        QVERIFY(!cut.error().isEmpty());
    }

    void panelStreamsFromAnOpenAiCompatibleServer() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        qputenv("OPENAI_API_KEY", "sk-test");
        je::saveOpenAiEndpoint({"http://localhost:11434/v1", "test-model"});
        je::AssistantPanel panel([] { return je::AssistantPanel::Context{}; }, {python, "-c", kFakeOpenAi});
        panel.setBackend("openai");
        auto* transcript = panel.findChild<QTextBrowser*>();
        panel.send("Hi?");
        // http 端點拿不到金鑰 / An http endpoint gets no key.
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("model=test-model users=1 key=False stream=True"), 15000);
        QTRY_VERIFY(button(panel, "Send")->isEnabled());
        panel.send("Again?");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("users=2 key=False"), 15000);
        je::saveOpenAiEndpoint({"https://api.example.com/v1", "test-model"});
        QTRY_VERIFY(button(panel, "Send")->isEnabled());
        panel.send("Third?");
        QTRY_VERIFY_WITH_TIMEOUT(transcript->toPlainText().contains("users=3 key=True"), 15000);
        qunsetenv("OPENAI_API_KEY");
        panel.setBackend("api");
    }

    void completionIsSuggestedOnlyWhenNothingMoved() {
        QCOMPARE(je::AiCompletion::cleanCompletion("```python\nreturn x\n```"), QString("return x"));
        QCOMPARE(je::AiCompletion::cleanCompletion("x + 1\n"), QString("x + 1"));
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        // 替身 curl：檢查請求是 effort low，回一段補全 / A stand-in curl: checks effort low and answers with a completion.
        const QString fake = QStringLiteral(
            "import json, sys\n"
            "body = json.loads(sys.stdin.read())\n"
            "text = 'sum(values)' if body['output_config']['effort'] == 'low' and '<code_before>' in body['messages'][0]['content'][0]['text'] else 'wrong'\n"
            "def send(e, d): sys.stdout.write('event: %s\\ndata: %s\\n\\n' % (e, json.dumps(d)))\n"
            "send('content_block_start', {'type': 'content_block_start', 'index': 0, 'content_block': {'type': 'text', 'text': ''}})\n"
            "send('content_block_delta', {'type': 'content_block_delta', 'index': 0, 'delta': {'type': 'text_delta', 'text': text}})\n"
            "send('message_stop', {'type': 'message_stop'})\n");
        qputenv("ANTHROPIC_API_KEY", "test-key");
        je::CodeEditor editor;
        editor.setPlainText("def total(values):\n    return ");
        QTextCursor cursor = editor.textCursor();
        cursor.movePosition(QTextCursor::End);
        editor.setTextCursor(cursor);
        je::AiCompletion completion({python, "-c", fake});
        QSignalSpy messages(&completion, &je::AiCompletion::message);
        completion.complete(&editor);
        auto* suggestion = je::InlineSuggestion::of(&editor);
        QTRY_COMPARE_WITH_TIMEOUT(suggestion->text(), QString("sum(values)"), 15000);
        QVERIFY(editor.toPlainText().endsWith("return "));
        QTest::keyClick(&editor, Qt::Key_Tab);
        QVERIFY(editor.toPlainText().endsWith("return sum(values)"));
        completion.complete(&editor);
        editor.insertPlainText("x");
        QTRY_VERIFY_WITH_TIMEOUT(messages.last().first().toString().contains("discarded"), 15000);
        QVERIFY(!editor.toPlainText().contains("sum(values)sum"));
        qunsetenv("ANTHROPIC_API_KEY");
    }
};

QTEST_MAIN(TestAssistant)
#include "test_assistant.moc"
