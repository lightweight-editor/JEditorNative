#pragma once

#include <QString>
#include <QStringList>

class QObject;

namespace je {

class FileAssociations;

/// 預設就列在 Windows 的「開啟檔案」裡；使用者關掉之後不再自己加回去。
/// The editor is listed under Windows' "Open with" by default. Once the user turns that off, it is not added again.
namespace open_with {

bool isWanted();
void setWanted(bool wanted);

/// 需要時登記或補上新的副檔名，第一次登記時為真。登記屬於另一份還在的程式時不搶。
/// Registers, or brings the extensions up to date, when needed; true when it was registered for the first time. A registration that
/// belongs to another copy which still exists is left alone.
bool registerIfNeeded(const FileAssociations& associations, const QStringList& extensions, const QString& description);

/// 啟動後在背景登記，第一次會發通知，可以從那裡關掉。window 是主視窗
/// Registers in the background after the start. The first time it posts a notification that can turn it off. window is the main window.
void start(QObject* window);

}  // namespace open_with

}  // namespace je
