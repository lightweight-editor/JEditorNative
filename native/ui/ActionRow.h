#pragma once

#include "ui/Icons.h"

#include <QPushButton>

namespace je {

/// 一整列的動作：圖示、名稱、可有可無的說明，右邊是快捷鍵。歡迎畫面與空白的編輯區用它，比置中的按鈕好掃視。
/// An action as a full row: icon, name, an optional description, and the shortcut on the right. The welcome screen
/// and the empty editor use it, since a list of these scans faster than centred buttons.
class ActionRow final : public QPushButton {
public:
    /// Primary 是畫面上最該按的那一個，用強調色填滿 / Primary is the one to press first, filled with the accent colour.
    enum class Look { Plain, Primary };

    ActionRow(IconId icon, const QString& title, QWidget* parent, Look look = Look::Plain);

    void setDescription(const QString& description);
    void setShortcutText(const QString& keys);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    IconId icon_;
    Look look_;
    QString description_;
    QString keys_;
};

}  // namespace je
