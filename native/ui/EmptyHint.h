#pragma once

#include <QLabel>
#include <QTimer>

#include <functional>

class QAbstractItemView;
class QTabWidget;

namespace je {

/// 清單或分頁沒有內容時，置中顯示的一句說明：告訴使用者這裡會出現什麼、怎麼讓它出現。有內容就自動收起。
/// One centred sentence over an empty list or tab group, telling what will appear there and how to get it. It goes
/// away as soon as there is something to show.
class EmptyHint final : public QLabel {
public:
    /// 清單的模型要先設好 / The view's model must be set beforehand.
    static EmptyHint* over(QAbstractItemView* view, const QString& text);
    static EmptyHint* over(QTabWidget* tabs, const QString& text);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    EmptyHint(QWidget* host, const QString& text, std::function<bool()> isEmpty);
    void refresh();
    void applyColour();

    std::function<bool()> isEmpty_;
    QTimer appear_;
    bool colouring_ = false;
};

}  // namespace je
