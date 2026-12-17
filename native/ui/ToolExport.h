#pragma once

#include <QString>

#include <functional>

class QObject;
class QWidget;

namespace je {

/// 清單與文件留在 GUI 執行緒。完成回呼以空字串表示已成功寫入。
/// Keep models and documents on the GUI thread. An empty error means the new file was committed.
void exportToolText(QWidget* source, const QString& destination, QObject* owner,
                    std::function<void(const QString& error)> finished);

}  // namespace je
