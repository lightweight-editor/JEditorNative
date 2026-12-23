#pragma once

#include "core/RemoteHost.h"

#include <QString>

#include <functional>

class QWidget;

namespace je {

/// 在遠端主機的 Python 用 pip 安裝套件（debugpy、pytest 或 coverage），成功後呼叫 done，失敗時說明原因。
/// Install a package (debugpy, pytest or coverage) with pip into the host's Python, calling done on success and
/// explaining a failure.
void installRemotePackage(QWidget* parent, const QString& title, const RemoteHost& host, const QString& package,
                          std::function<void()> done);

}  // namespace je
