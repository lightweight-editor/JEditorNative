#include "ui/EmptyHint.h"

#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QAbstractItemView>
#include <QEvent>
#include <QTabWidget>

namespace je {

namespace {

// 清單更新時常先清空再分批填入，等一下才顯示就不會閃 / Lists are often cleared and refilled in batches; waiting a moment avoids a flash.
constexpr int kAppearDelayMs = 150;

}  // namespace

EmptyHint* EmptyHint::over(QAbstractItemView* view, const QString& text) {
    auto* hint = new EmptyHint(view->viewport(), text, [view] {
        const QAbstractItemModel* model = view->model();
        return model == nullptr || model->rowCount(view->rootIndex()) == 0;
    });
    const QAbstractItemModel* model = view->model();
    connect(model, &QAbstractItemModel::rowsInserted, hint, &EmptyHint::refresh);
    connect(model, &QAbstractItemModel::rowsRemoved, hint, &EmptyHint::refresh);
    connect(model, &QAbstractItemModel::modelReset, hint, &EmptyHint::refresh);
    connect(model, &QAbstractItemModel::layoutChanged, hint, &EmptyHint::refresh);
    return hint;
}

EmptyHint* EmptyHint::over(QTabWidget* tabs, const QString& text) {
    auto* hint = new EmptyHint(tabs, text, [tabs] { return tabs->count() == 0; });
    connect(tabs, &QTabWidget::currentChanged, hint, &EmptyHint::refresh);
    return hint;
}

EmptyHint::EmptyHint(QWidget* host, const QString& text, std::function<bool()> isEmpty)
    : QLabel(text, host), isEmpty_(std::move(isEmpty)) {
    setObjectName(QStringLiteral("emptyHint"));
    setAlignment(Qt::AlignCenter);
    setWordWrap(true);
    setTextFormat(Qt::PlainText);
    // 底下的清單照樣收得到滑鼠（右鍵選單、拖放）/ The list below still gets the mouse, for its context menu and drops.
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setMargin(uiUnit() / 2);
    host->installEventFilter(this);
    appear_.setSingleShot(true);
    appear_.setInterval(kAppearDelayMs);
    connect(&appear_, &QTimer::timeout, this, [this] { setVisible(isEmpty_()); });
    applyColour();
    hide();
    refresh();
}

void EmptyHint::refresh() {
    setGeometry(parentWidget()->rect());
    if (!isEmpty_()) {
        appear_.stop();
        hide();
    } else if (isHidden()) {
        appear_.start();
    }
}

void EmptyHint::applyColour() {
    colouring_ = true;
    QPalette colours = parentWidget()->palette();
    colours.setColor(QPalette::WindowText, currentTheme().mutedForeground);
    setPalette(colours);
    colouring_ = false;
}

bool EmptyHint::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
    }
    return QLabel::eventFilter(watched, event);
}

void EmptyHint::changeEvent(QEvent* event) {
    QLabel::changeEvent(event);
    // 換主題時跟著換色；自己設調色盤也會引發同一個事件，所以要擋掉
    // Recolour with the theme. Setting the palette here raises the same event, hence the guard.
    if (event->type() == QEvent::PaletteChange && !colouring_) {
        applyColour();
    }
}

}  // namespace je
