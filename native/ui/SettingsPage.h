#pragma once

#include <QString>
#include <QWidget>

namespace je {

/// 設定對話框的一頁：各功能自己提供頁面，按「套用」或「確定」時呼叫 apply() 寫入設定並立即生效。
/// One page of the Settings dialog: each feature supplies its own page, and apply() writes the
/// settings and puts them into effect when the user presses Apply or OK.
class SettingsPage : public QWidget {
public:
    using QWidget::QWidget;

    /// 左側清單顯示的名稱 / The name shown in the list on the left.
    virtual QString title() const = 0;
    virtual void apply() = 0;
};

}  // namespace je
