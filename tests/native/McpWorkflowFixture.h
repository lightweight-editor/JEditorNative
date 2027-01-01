#pragma once

#include "McpStdio.h"

#include <QUuid>

namespace mcp_fixture {

inline QString newId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

inline QJsonObject workflowStep(Client& client) {
    return QJsonDocument::fromJson(client.call("get_workflow_step").toUtf8()).object();
}

inline QJsonObject report(const QJsonObject& shared, int index = 0) {
    const auto item = shared.value("items").toArray().at(index).toObject();
    return {{"share_id", shared.value("share_id")}, {"step_id", shared.value("step_id")},
            {"version", shared.value("version")}, {"attempt_id", shared.value("attempt_id")},
            {"item_id", item.value("id")}, {"revision", item.value("revision")}, {"status", "working"}};
}

inline void denied(Client& client, const QJsonObject& arguments) {
    client.call("get_workflow_step");
    QVERIFY(client.failed);
    client.call("report_workflow_progress", arguments);
    QVERIFY(client.failed);
}

}  // namespace mcp_fixture
