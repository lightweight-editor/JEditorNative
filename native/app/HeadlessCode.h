#pragma once

#include "core/McpCodeTools.h"

#include <memory>

namespace je {

class HeadlessCode final : public QObject {
public:
    HeadlessCode(const QString& root, CheckpointQueue* checkpoints, McpCodeTools::Resolve resolve, QObject* parent);

    bool answer(const QString& name, const QJsonObject& arguments, const McpCodeTools::Reply& reply, const std::function<bool()>& mayWrite);

private:
    void start();
    void applyRename(const McpCodeTools::Rename& rename, const McpCodeTools::Reply& reply, const std::function<bool()>& mayWrite);

    QString root_;
    CheckpointQueue* checkpoints_;
    McpCodeTools::Resolve resolve_;
    std::unique_ptr<McpCodeTools> tools_;
};

}  // namespace je
