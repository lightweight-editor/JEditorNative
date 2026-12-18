#include "core/ClaudeChat.h"
#include "ui/AiCompletion.h"
#include "ui/AssistantPanel.h"
#include "ui/CodeEditor.h"

#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTextBrowser>
#include <QTextCursor>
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
        const QJsonObject body = QJsonDocument::fromJson(je::claudeRequestBody("system", {{"user", QJsonArray{QJsonObject{{"type", "text"}, {"text", "hi"}}}}})).object();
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

    void completionIsInsertedSelectedOnlyWhenNothingMoved() {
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
        QTRY_VERIFY_WITH_TIMEOUT(editor.toPlainText().endsWith("return sum(values)"), 15000);
        QCOMPARE(editor.textCursor().selectedText(), QString("sum(values)"));
        completion.complete(&editor);
        editor.insertPlainText("x");
        QTRY_VERIFY_WITH_TIMEOUT(messages.last().first().toString().contains("discarded"), 15000);
        QVERIFY(!editor.toPlainText().contains("sum(values)sum"));
        qunsetenv("ANTHROPIC_API_KEY");
    }
};

QTEST_MAIN(TestAssistant)
#include "test_assistant.moc"
