#include "ui/WindowChrome.h"

#include "ui/Theme.h"

#include <QApplication>
#include <QEvent>
#include <QWidget>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <dwmapi.h>
#endif

namespace je::chrome {

namespace {

#ifdef Q_OS_WIN
// Windows SDK 的 DWMWINDOWATTRIBUTE 數值；寫成常數讓較舊的 SDK 也能編譯
// Values of the Windows SDK's DWMWINDOWATTRIBUTE, spelled out so older SDKs compile too.
constexpr DWORD kDarkMode = 20;
constexpr DWORD kCornerPreference = 33;
constexpr DWORD kBorderColor = 34;
constexpr DWORD kCaptionColor = 35;
constexpr DWORD kTextColor = 36;
constexpr int kSmallRoundCorners = 3;

COLORREF colorRef(const QColor& color) {
    return RGB(color.red(), color.green(), color.blue());
}

template <typename Value>
void setAttribute(const QWidget* widget, DWORD attribute, Value value) {
    // 不支援的版本回傳錯誤，忽略即可 / Versions without support return an error, which is simply ignored.
    DwmSetWindowAttribute(reinterpret_cast<HWND>(widget->winId()), attribute, &value, sizeof(value));
}

bool hasNativeWindow(const QWidget* widget) {
    return QGuiApplication::platformName() == QLatin1StringView("windows") && widget->isWindow()
           && widget->testAttribute(Qt::WA_WState_Created);
}
#endif

/// 視窗顯示時才有系統視窗可以設定 / There is a system window to adjust only once the widget is shown.
class PopupCorners final : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
#ifdef Q_OS_WIN
        if (auto* widget = qobject_cast<QWidget*>(watched); widget != nullptr && event->type() == QEvent::Show && hasNativeWindow(widget)) {
            setAttribute(widget, kCornerPreference, kSmallRoundCorners);
            setAttribute(widget, kBorderColor, colorRef(currentTheme().border));
        }
#endif
        return QObject::eventFilter(watched, event);
    }
};

class TitleBars final : public QObject {
public:
    explicit TitleBars(QObject* parent) : QObject(parent) {
        connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [] {
            for (QWidget* window : QApplication::topLevelWidgets()) {
                tintTitleBar(window);
            }
        });
        qApp->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        // 應用程式層的過濾器會看到每個事件：先比對型別，其他事件只多一次整數比較
        // An application-wide filter sees every event, so the type is compared first: others cost one comparison.
        if (event->type() == QEvent::Show && watched->isWidgetType()) {
            tintTitleBar(static_cast<QWidget*>(watched));
        }
        return false;
    }
};

}  // namespace

void tintTitleBar(QWidget* window) {
#ifdef Q_OS_WIN
    const Qt::WindowType type = window->windowType();
    if ((type != Qt::Window && type != Qt::Dialog && type != Qt::Tool) || !hasNativeWindow(window)) {
        return;
    }
    const Theme& theme = currentTheme();
    setAttribute(window, kDarkMode, static_cast<BOOL>(theme.dark));
    setAttribute(window, kCaptionColor, colorRef(theme.windowBackground));
    setAttribute(window, kTextColor, colorRef(theme.foreground));
    setAttribute(window, kBorderColor, colorRef(theme.border));
#else
    Q_UNUSED(window)
#endif
}

void roundPopup(QWidget* popup) {
    constexpr char kName[] = "jePopupCorners";
    if (popup->findChild<QObject*>(QLatin1StringView(kName), Qt::FindDirectChildrenOnly) != nullptr) {
        return;
    }
    auto* corners = new PopupCorners(popup);
    corners->setObjectName(QLatin1StringView(kName));
    popup->installEventFilter(corners);
}

void followTheme() {
    static TitleBars* bars = new TitleBars(qApp);
    Q_UNUSED(bars)
}

}  // namespace je::chrome
