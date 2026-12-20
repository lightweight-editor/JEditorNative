#include "ui/NotificationCenter.h"

#include "core/Settings.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QCoreApplication>
#include <QEnterEvent>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// 整個程式共用，不分專案（PyCharm 的通知設定也是全域）/ Program-wide, never per project (global in PyCharm too).
constexpr char kGroupsKey[] = "notifications/groups";
constexpr char kGroupContext[] = "je::NotificationCenter";
// 以 16 像素行高設計的尺寸 / Sizes designed for a 16-pixel line height.
constexpr int kBalloonWidth = 340;
constexpr int kBalloonMargin = 8;
constexpr int kBalloonSpacing = 6;
constexpr int kBalloonPadding = 10;
constexpr int kStripeWidth = 3;
constexpr int kCornerRadius = 4;
/// 泡泡裡的內文太長時截斷，完整內容在工具視窗 / Long content is cut in the balloon; the tool window has all of it.
constexpr qsizetype kBalloonTextLimit = 400;

QString titleWithCount(const NotificationEntry& entry) {
    return entry.count > 1 ? QStringLiteral("%1 (%2)").arg(entry.title).arg(entry.count) : entry.title;
}

QString shortened(const QString& text) {
    return text.size() > kBalloonTextLimit ? text.left(kBalloonTextLimit).trimmed() + QChar(0x2026) : text;
}

QString actionLinks(const QList<NotificationAction>& actions) {
    QStringList links;
    for (qsizetype i = 0; i < actions.size(); ++i) {
        links.append(QStringLiteral("<a href=\"%1\">%2</a>").arg(i).arg(actions.at(i).label.toHtmlEscaped()));
    }
    return links.join(QStringLiteral("&nbsp;&nbsp;&nbsp;"));
}

QColor typeColor(NotificationType type, const QPalette& palette) {
    switch (type) {
    case NotificationType::Warning:
        return currentTheme().warningUnderline;
    case NotificationType::Error:
        return currentTheme().errorUnderline;
    case NotificationType::Information:
        break;
    }
    return palette.color(QPalette::Accent);
}

QLabel* wrappedLabel(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setWordWrap(true);
    label->setFocusPolicy(Qt::NoFocus);
    return label;
}

/// 泡泡可能正在送自己的訊號，一律延後刪除 / A balloon may be inside its own signal, so deletion is always deferred.
void discard(NotificationBalloon* balloon) {
    if (balloon != nullptr) {
        balloon->hide();
        balloon->deleteLater();
    }
}

}  // namespace

QIcon notificationIcon(NotificationType type, const QStyle* style) {
    switch (type) {
    case NotificationType::Warning:
        return style->standardIcon(QStyle::SP_MessageBoxWarning);
    case NotificationType::Error:
        return style->standardIcon(QStyle::SP_MessageBoxCritical);
    case NotificationType::Information:
        break;
    }
    return style->standardIcon(QStyle::SP_MessageBoxInformation);
}

NotificationBalloon::NotificationBalloon(const NotificationEntry& entry, QWidget* parent)
    : QFrame(parent),
      icon_(new QLabel(this)),
      title_(wrappedLabel(this)),
      content_(wrappedLabel(this)),
      actions_(wrappedLabel(this)),
      hideTimer_(new QTimer(this)) {
    setObjectName(QStringLiteral("NotificationBalloon"));
    // 泡泡只是提示，不能把游標從編輯器搶走 / A balloon is only a hint; it must never pull the caret out of the editor.
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    title_->setTextFormat(Qt::PlainText);
    content_->setTextFormat(Qt::PlainText);
    actions_->setTextFormat(Qt::RichText);
    actions_->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
    connect(actions_, &QLabel::linkActivated, this, [this](const QString& link) { emit actionRequested(id_, link.toInt()); });
    auto* close = new QToolButton(this);
    close->setAutoRaise(true);
    close->setFocusPolicy(Qt::NoFocus);
    close->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
    close->setIconSize(QSize(uiUnit() / 2, uiUnit() / 2));
    close->setToolTip(tr("Close"));
    connect(close, &QToolButton::clicked, this, [this] { emit closeRequested(id_, true); });
    auto* layout = new QGridLayout(this);
    const int padding = scaled(kBalloonPadding);
    layout->setContentsMargins(padding + scaled(kStripeWidth), padding, padding, padding);
    layout->addWidget(icon_, 0, 0, Qt::AlignTop);
    layout->addWidget(title_, 0, 1);
    layout->addWidget(close, 0, 2, Qt::AlignTop);
    layout->addWidget(content_, 1, 1, 1, 2);
    layout->addWidget(actions_, 2, 1, 1, 2);
    layout->setColumnStretch(1, 1);
    hideTimer_->setSingleShot(true);
    hideTimer_->setInterval(kHideMs);
    connect(hideTimer_, &QTimer::timeout, this, [this] { emit closeRequested(id_, false); });
    setEntry(entry);
}

void NotificationBalloon::setEntry(const NotificationEntry& entry) {
    id_ = entry.id;
    type_ = entry.type;
    sticky_ = entry.sticky;
    icon_->setPixmap(notificationIcon(entry.type, style()).pixmap(uiUnit()));
    title_->setText(titleWithCount(entry));
    content_->setText(shortened(entry.content));
    content_->setVisible(!entry.content.isEmpty());
    actions_->setText(actionLinks(entry.actions));
    actions_->setVisible(!entry.actions.isEmpty());
    setAccessibleName(entry.title);
    update();
    restartClock();
}

void NotificationBalloon::restartClock() {
    // 常駐的泡泡、或滑鼠正停在上面時不計時 / No clock for a sticky balloon or while the mouse rests on it.
    if (sticky_ || underMouse()) {
        hideTimer_->stop();
    } else {
        hideTimer_->start();
    }
}

void NotificationBalloon::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    // 顏色在繪製時才讀，換主題後自動跟上 / Colours are read while painting, so a theme change follows by itself.
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(palette().color(QPalette::Mid));
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawRoundedRect(frame, kCornerRadius, kCornerRadius);
    painter.setPen(Qt::NoPen);
    painter.setBrush(typeColor(type_, palette()));
    painter.drawRect(QRectF(frame.left(), frame.top() + kCornerRadius, scaled(kStripeWidth), frame.height() - 2 * kCornerRadius));
}

void NotificationBalloon::mouseReleaseEvent(QMouseEvent* event) {
    // 點泡泡本身就收起來，像 PyCharm / Clicking the balloon itself dismisses it, as in PyCharm.
    if (event->button() == Qt::LeftButton) {
        emit closeRequested(id_, true);
    }
}

void NotificationBalloon::enterEvent(QEnterEvent* event) {
    hideTimer_->stop();
    QFrame::enterEvent(event);
}

void NotificationBalloon::leaveEvent(QEvent* event) {
    QFrame::leaveEvent(event);
    if (!sticky_) {
        hideTimer_->start();
    }
}

NotificationCenter::NotificationCenter(QWidget* window) : QObject(window), window_(window) {
    setObjectName(QStringLiteral("NotificationCenter"));
    window_->installEventFilter(this);
}

NotificationCenter* NotificationCenter::of(const QObject* context) {
    // 往上找到所在的視窗；對話框再往它的父視窗找 / Walk up to the containing window; for a dialog, on to its parent.
    for (const QObject* object = context; object != nullptr;) {
        if (const auto* widget = qobject_cast<const QWidget*>(object)) {
            const QWidget* top = widget->window();
            if (auto* center = top->findChild<NotificationCenter*>(QString(), Qt::FindDirectChildrenOnly)) {
                return center;
            }
            object = top->parent();
        } else {
            object = object->parent();
        }
    }
    return nullptr;
}

bool NotificationCenter::post(const QObject* context, Notification notification) {
    NotificationCenter* center = of(context);
    if (center == nullptr) {
        return false;
    }
    center->post(std::move(notification));
    return true;
}

quint64 NotificationCenter::post(Notification notification) {
    if (policies().registerGroup(notification.group)) {
        savePolicies();
    }
    const NotificationDisplay display = policies().display(notification.group);
    const NotificationPostResult result = log_.add(std::move(notification), display, QDateTime::currentDateTime());
    if (result.balloon && !quiet_) {
        if (const NotificationEntry* entry = log_.find(result.id)) {
            showBalloon(*entry);
        }
    }
    notifyChanged();
    return result.id;
}

void NotificationCenter::markRead(quint64 id) {
    if (log_.markRead(id)) {
        notifyChanged();
    }
}

void NotificationCenter::markAllRead() {
    if (log_.markAllRead()) {
        notifyChanged();
    }
}

void NotificationCenter::clear() {
    discardBalloons();
    log_.clear();
    notifyChanged();
}

void NotificationCenter::runAction(quint64 id, int index) {
    const NotificationEntry* entry = log_.find(id);
    if (entry == nullptr || index < 0 || index >= entry->actions.size()) {
        return;
    }
    // 先複製：動作可能發新通知，記錄裡的項目會移動 / Copied first: the action may post and move the log's entries.
    const std::function<void()> run = entry->actions.at(index).run;
    closeBalloon(id);
    markRead(id);
    if (run) {
        run();
    }
}

void NotificationCenter::setQuiet(bool quiet) {
    quiet_ = quiet;
    if (quiet) {
        discardBalloons();
    }
}

void NotificationCenter::discardBalloons() {
    for (const QPointer<NotificationBalloon>& balloon : std::as_const(balloons_)) {
        discard(balloon.data());
    }
    balloons_.clear();
}

QList<NotificationBalloon*> NotificationCenter::balloons() const {
    QList<NotificationBalloon*> list;
    for (const QPointer<NotificationBalloon>& balloon : balloons_) {
        if (balloon != nullptr) {
            list.append(balloon.data());
        }
    }
    return list;
}

NotificationPolicies& NotificationCenter::policies() {
    static NotificationPolicies shared = NotificationPolicies::decode(openSettings()->value(kGroupsKey).toStringList());
    return shared;
}

void NotificationCenter::savePolicies() {
    openSettings()->setValue(kGroupsKey, policies().encode());
}

QString NotificationCenter::groupName(const QString& group) {
    const QByteArray source = group.toUtf8();
    return QCoreApplication::translate(kGroupContext, source.constData());
}

void NotificationCenter::showBalloon(const NotificationEntry& entry) {
    balloons_.removeIf([](const QPointer<NotificationBalloon>& balloon) { return balloon == nullptr; });
    const auto same = std::find_if(balloons_.begin(), balloons_.end(),
                                   [&entry](const QPointer<NotificationBalloon>& balloon) { return balloon->id() == entry.id; });
    if (same != balloons_.end()) {
        // 合併的通知更新原本的泡泡，移到最新的位置 / A merged notification updates its balloon and moves it to newest.
        QPointer<NotificationBalloon> balloon = *same;
        balloons_.erase(same);
        balloons_.append(balloon);
        balloon->setEntry(entry);
        layoutBalloons();
        return;
    }
    while (balloons_.size() >= kMaxBalloons) {
        discard(balloons_.takeFirst());
    }
    auto* balloon = new NotificationBalloon(entry, window_);
    connect(balloon, &NotificationBalloon::closeRequested, this, [this](quint64 id, bool read) {
        if (read) {
            markRead(id);
        }
        closeBalloon(id);
    });
    connect(balloon, &NotificationBalloon::actionRequested, this, &NotificationCenter::runAction);
    balloons_.append(balloon);
    if (auto* status = window_->findChild<QStatusBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        status->installEventFilter(this);
    }
    layoutBalloons();
    balloon->show();
}

void NotificationCenter::closeBalloon(quint64 id) {
    for (qsizetype i = 0; i < balloons_.size(); ++i) {
        if (balloons_.at(i) != nullptr && balloons_.at(i)->id() == id) {
            discard(balloons_.takeAt(i));
            break;
        }
    }
    layoutBalloons();
}

void NotificationCenter::layoutBalloons() {
    const auto* status = window_->findChild<QStatusBar*>(QString(), Qt::FindDirectChildrenOnly);
    const int margin = scaled(kBalloonMargin);
    const int bottom = status != nullptr && status->isVisible() ? status->geometry().top() : window_->height();
    const int width = std::max(uiUnit(), std::min(scaled(kBalloonWidth), window_->width() - 2 * margin));
    int y = bottom - margin;
    // 最新的在最下面，較舊的往上疊 / The newest sits at the bottom; older ones stack above it.
    for (auto it = balloons_.crbegin(); it != balloons_.crend(); ++it) {
        NotificationBalloon* balloon = it->data();
        if (balloon == nullptr) {
            continue;
        }
        const int forWidth = balloon->heightForWidth(width);
        const int height = forWidth > 0 ? forWidth : balloon->sizeHint().height();
        balloon->setGeometry(window_->width() - margin - width, y - height, width, height);
        balloon->raise();
        y -= height + scaled(kBalloonSpacing);
    }
}

void NotificationCenter::notifyChanged() {
    emit changed();
    const int unread = log_.unreadCount();
    if (unread != lastUnread_) {
        lastUnread_ = unread;
        emit unreadChanged(unread);
    }
}

bool NotificationCenter::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (!balloons_.isEmpty() && (type == QEvent::Resize || type == QEvent::Show || type == QEvent::Hide)) {
        layoutBalloons();
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace je
