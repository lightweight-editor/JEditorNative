#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>

class QStackedWidget;
class QTabWidget;
class QWidget;

namespace je {

/// 把一列元件放在分頁列與分頁內容之間，內容往下讓出位置；QTabWidget 沒有這樣的欄位，所以在它排版之後調整。
/// Places a row between a tab widget's tab bar and its pages, which move down to make room. QTabWidget has no such
/// slot, so the geometry is adjusted after it lays itself out.
class TabPageRow final : public QObject {
public:
    explicit TabPageRow(QWidget* row);

    /// 換到另一組分頁；同一組不做事 / Move to another tab widget; does nothing when already there.
    void moveTo(QTabWidget* tabs);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    QWidget* row_;
    QPointer<QTabWidget> tabs_;
    QPointer<QStackedWidget> pages_;
    /// QTabWidget 給內容的位置，以及讓出一列之後的位置 / Where QTabWidget puts the pages, and where they go after making room.
    QRect given_;
    QRect placed_;
};

}  // namespace je
