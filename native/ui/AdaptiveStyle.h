#pragma once

#include <QProxyStyle>

namespace je {

/// 讓圖示、工具列、分頁、核取方塊與捲軸跟著介面字型縮放的樣式包裝；底下可以是 Fusion 或 Windows 11。
/// 字型或縮放改變時建立新的一個，所以尺寸只在建構時算一次，畫面時不花額外的 CPU。
/// A style wrapper that sizes icons, toolbars, tabs, check boxes and scroll bars from the UI font;
/// the base can be Fusion or Windows 11. A new one is made whenever the font or scale changes, so the
/// sizes are computed once at construction and painting costs nothing extra.
class AdaptiveStyle : public QProxyStyle {
public:
    explicit AdaptiveStyle(QStyle* base);

    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents,
                           const QWidget* widget = nullptr) const override;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget = nullptr) const override;
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget = nullptr) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption* option = nullptr, const QWidget* widget = nullptr) const override;

private:
    int unit_;
};

}  // namespace je
