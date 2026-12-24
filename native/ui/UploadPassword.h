#pragma once

#include "core/RemoteHost.h"

#include <QString>

#include <functional>

class QWidget;

namespace je {

/// 問 FTP 主機的密碼；按下確定才呼叫 next。密碼只交給 next，不寫進設定或記錄。
/// Ask for an FTP host's password; next is called only when the user confirms. The password goes to next alone and never
/// into settings or logs.
void askUploadPassword(QWidget* parent, const RemoteHost& host, std::function<void(const QString&)> next);

}  // namespace je
