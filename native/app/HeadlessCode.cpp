#include "app/HeadlessCode.h"

#include "core/Checkpoints.h"
#include "core/FileIndex.h"
#include "core/LspManager.h"
#include "core/McpDiskRename.h"
#include "ui/RunJobs.h"

#include <utility>

namespace je {

HeadlessCode::HeadlessCode(const QString& root, CheckpointQueue* checkpoints, McpCodeTools::Resolve resolve, QObject* parent)
    : QObject(parent), root_(root), checkpoints_(checkpoints), resolve_(std::move(resolve)) {}

bool HeadlessCode::answer(const QString& name, const QJsonObject& arguments, const McpCodeTools::Reply& reply, const std::function<bool()>& mayWrite) {
    if (!McpCodeTools::supports(name)) {
        return false;
    }
    if (!tools_) {
        start();
    }
    tools_->answer(name, arguments, reply, [this, mayWrite](const McpCodeTools::Rename& rename, const McpCodeTools::Reply& done) {
        applyRename(rename, done, mayWrite);
    });
    return true;
}

void HeadlessCode::start() {
    auto* lsp = new LspManager(this);
    lsp->setProjectRoot(root_);
    lsp->setPythonInterpreterSource([root = root_] { return resolveProjectPython(root, {}); });
    auto* index = new FileIndex(this);
    connect(index, &FileIndex::externalChanges, lsp, &LspManager::reportFileChanges);
    index->rebuild(root_);

    McpCodeTools::Hooks hooks;
    hooks.documents.resolveOnDisk = resolve_;
    hooks.projectPath = resolve_;
    tools_ = std::make_unique<McpCodeTools>(lsp, index, checkpoints_, std::move(hooks), nullptr);
}

void HeadlessCode::applyRename(const McpCodeTools::Rename& rename, const McpCodeTools::Reply& reply, const std::function<bool()>& mayWrite) {
    auto result = std::make_shared<QJsonObject>();
    checkpoints_->run(this, [root = root_, resolve = resolve_, mayWrite, rename, result](const CheckpointStore& store, const QString&) {
        if (store.isValid() && pathKey(store.git.root) == pathKey(root) && mayWrite()) {
            QString error;
            const QString tree = snapshotTree(store, &error);
            if (!tree.isEmpty() && error.isEmpty()) {
                recordCheckpoint(store, tree, Checkpoint::Kind::Automatic);
            }
        }
        *result = applyMcpDiskRename(rename, resolve, mayWrite);
    }, [result, reply] { reply(*result); });
}

}  // namespace je
