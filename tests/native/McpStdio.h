#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QtTest>

namespace mcp_fixture {

inline QJsonObject request(const char* method, int id = 1, const QJsonObject& params = {}) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"method", QLatin1String(method)}, {"params", params}};
}

inline void writeFile(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

class Client {
public:
    /// 比一次呼叫最多能等的 45 秒長 / Longer than the 45 seconds that one call may wait.
    static constexpr int kAnswerMs = 60000;
    static constexpr int kStopMs = 12000;

    explicit Client(const QString& folder, const QStringList& arguments = {"--stdio"},
                    const QProcessEnvironment& environment = QProcessEnvironment(QProcessEnvironment::InheritFromParent)) {
        process_.setWorkingDirectory(folder);
        process_.setProcessEnvironment(environment);
        process_.start(QStringLiteral(JEDITOR_MCP_HELPER), arguments);
        process_.waitForStarted();
    }
    ~Client() {
        process_.closeWriteChannel();
        if (process_.state() != QProcess::NotRunning && !process_.waitForFinished(kStopMs)) {
            QTest::qFail("MCP server did not finish on EOF", __FILE__, __LINE__);
            process_.kill();
            process_.waitForFinished(kStopMs);
        } else if (process_.exitStatus() != QProcess::NormalExit || process_.exitCode() != 0) {
            QTest::qFail("MCP server exited abnormally", __FILE__, __LINE__);
        }
    }

    QJsonObject ask(const char* method, const QJsonObject& params = {}) {
        const int id = ++id_;
        process_.write(QJsonDocument(request(method, id, params)).toJson(QJsonDocument::Compact) + '\n');
        QJsonObject answer;
        // 等待時編輯器也要能處理事件 / The editor must be able to process events while this waits.
        const bool answered = QTest::qWaitFor([&] {
            while (process_.canReadLine()) {
                const QJsonObject message = QJsonDocument::fromJson(process_.readLine()).object();
                if (message.contains("id")) {
                    answer = message;
                    return answer.value("id").toInt() == id;
                }
                notifications.append(message.value("method").toString());
            }
            return false;
        }, kAnswerMs);
        return answered ? answer : QJsonObject();
    }

    QString call(const char* tool, const QJsonObject& arguments = {}) {
        const auto answer = ask("tools/call", {{"name", QLatin1String(tool)}, {"arguments", arguments}});
        const auto result = answer.value("result").toObject();
        if (result.value("content").toArray().isEmpty()) {
            QTest::qFail(qPrintable(QStringLiteral("No tool result for %1: %2").arg(QLatin1String(tool), QString::fromUtf8(QJsonDocument(answer).toJson()))),
                         __FILE__, __LINE__);
            failed = true;
            return {};
        }
        failed = result.value("isError").toBool();
        return result.value("content").toArray().first().toObject().value("text").toString();
    }

    bool failed = false;
    QStringList notifications;

private:
    QProcess process_;
    int id_ = 0;
};

}  // namespace mcp_fixture
