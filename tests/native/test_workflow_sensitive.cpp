#include "core/WorkflowSensitive.h"

#include <QtTest>

using namespace je;

class TestWorkflowSensitive : public QObject {
    Q_OBJECT

private slots:
    void reviewPatterns() {
        for (const auto& text : {"api_key=unit-test-value", "APP_PASSWORD: demo", "Authorization: Bearer example-text",
                                 "https://user:value@invalid.test/", "-----BEGIN RSA PRIVATE KEY-----", "--token dummy",
                                 "{\"secret\":\"example\"}", "accessToken=demo", "client-secret = demo"}) {
            QVERIFY(workflowSensitive(text));
        }
        for (const auto& text : {"Check password handling", "Review {{input.focus}}", "token: ${{ secrets.CI }}",
                                 "No API keys", "src/token.cpp", "https://invalid.test/"}) {
            QVERIFY(!workflowSensitive(text));
        }
    }
};

QTEST_GUILESS_MAIN(TestWorkflowSensitive)
#include "test_workflow_sensitive.moc"
