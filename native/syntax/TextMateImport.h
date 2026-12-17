#pragma once

#include "core/PluginFiles.h"

namespace je {

/// 只複製通過編譯的語法。套件裡的指令、腳本與其他外部檔案不會被安裝。
/// Stage only validated grammars. Commands, scripts and unrelated files stay outside the installation.
std::optional<PluginInstallPlan> planTextMateInstall(const QString& source, const QString& pluginsDir,
                                                     const std::atomic_bool& cancel, QString* error);

}  // namespace je
