#pragma once

#include "core/PluginRegistry.h"

#include <atomic>

namespace je {

// 外掛與語言登錄表會在執行中更新。跨執行緒只傳值，不借用其中的指標。
// Registries can change at runtime. Pass value snapshots across threads, never pointers into them.
struct LspCatalog {
    QString language;
    QString root;
    QString applicationDir;
    QList<QStringList> defaults;
    QList<PluginInfo> plugins;
};

LspCatalog lspCatalog(const QString& language, const QString& root);

enum class ProviderRole { Primary, Additional };

struct LspProvider {
    ProviderRole role;
    QStringList command;
    QString id;
    bool formatting = false;
};

struct LspPlan {
    QList<LspProvider> providers;
    bool primaryConfigured = false;
    bool truncated = false;
};

// 以下函式會檢查磁碟、設定和執行檔，請在背景呼叫。
// These probe files, settings and executables and belong on a worker.
QString bundledPythonServer(const QString& applicationDir);
QList<QStringList> primaryServerCandidates(const LspCatalog& catalog);
LspPlan resolveProviders(const LspCatalog& catalog, const std::atomic_bool& cancelled,
                         const QStringList& remotePythonServer = {});

}  // namespace je
