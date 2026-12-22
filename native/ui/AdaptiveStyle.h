#pragma once

#include <QProxyStyle>

class QFrame;

namespace je {

/// 讓圖示、工具列、分頁、核取方塊與捲軸跟著介面字型縮放的樣式包裝；底下可以是 Fusion 或 Windows 11。
/// 底下是 Fusion 時，所有主題的控制項都由 ui/FlatPainter 畫成同一套平面外觀；選了其他樣式就保留它原本的
/// 畫法。字型或縮放改變時建立新的一個，所以尺寸只在建構時算一次，畫面時不花額外的 CPU。
/// A style wrapper that sizes icons, toolbars, tabs, check boxes and scroll bars from the UI font; the base
/// can be Fusion or Windows 11. Over Fusion, ui/FlatPainter paints the controls of every theme in one flat
/// look; any other base keeps its own painting. A new one is made whenever the font or scale changes, so
/// the sizes are computed once at construction and painting costs nothing extra.
class AdaptiveStyle : public QProxyStyle {
public:
    /// 選單列上這個屬性指定項目上下的留白，讓它填滿標題列 / On a menu bar, this property sets the space above and below the
    /// items, so the bar can fill the header.
    static constexpr char kMenuBarMargin[] = "jeMenuBarMargin";

    /// 主視窗裡的清單與文字區平常不畫外框；要輸入的文字區設這個屬性，看得出可以打字
    /// Lists and text areas in the main window have no frame. A text area meant for typing sets this property, so it
    /// looks like a field.
    static constexpr char kFramed[] = "jeFramed";
    static void setFramed(QFrame* field);

    explicit AdaptiveStyle(QStyle* base);

    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents,
                           const QWidget* widget = nullptr) const override;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget = nullptr) const override;
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget = nullptr) const override;
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter,
                            const QWidget* widget = nullptr) const override;
    QRect subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget = nullptr) const override;
    QRect subControlRect(ComplexControl control, const QStyleOptionComplex* option, SubControl part,
                         const QWidget* widget = nullptr) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption* option = nullptr, const QWidget* widget = nullptr) const override;
    int styleHint(StyleHint hint, const QStyleOption* option = nullptr, const QWidget* widget = nullptr,
                  QStyleHintReturn* result = nullptr) const override;
    using QProxyStyle::polish;
    void polish(QWidget* widget) override;

private:
    bool drawFlatControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const;
    bool drawFlatLabel(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const;
    void drawToolButton(const QStyleOptionComplex* option, QPainter* painter, const QWidget* widget) const;
    QSize flatSize(ContentsType type, const QStyleOption* option, const QSize& contents, const QSize& base, const QWidget* widget) const;
    int flatMetric(PixelMetric metric, const QWidget* widget) const;

    int unit_;
    bool flat_;
};

}  // namespace je
