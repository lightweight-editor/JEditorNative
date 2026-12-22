#pragma once

#include "ui/Icons.h"

#include <QList>
#include <QWidget>

class QAction;
class QTabWidget;

namespace je {

/// 沒有開啟檔案時蓋在分頁上的畫面：最常用的幾個入口與它們的快捷鍵。不佔一個檔案分頁，也不影響分割檢視。
/// What covers an empty tab group: the most used ways in, with their shortcuts. It takes no document tab and leaves
/// split views alone.
class EmptyEditor final : public QWidget {
public:
    struct Entry {
        IconId icon;
        QAction* action;
    };

    EmptyEditor(QTabWidget* tabs, const QList<Entry>& entries);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
};

}  // namespace je
