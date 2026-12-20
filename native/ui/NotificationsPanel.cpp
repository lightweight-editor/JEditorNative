#include "ui/NotificationsPanel.h"

#include "core/Notifications.h"
#include "ui/NotificationCenter.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

#include <optional>

namespace je {

namespace {

constexpr char kActionScheme[] = "notification-action";
constexpr char kIconScheme[] = "notification-icon";
/// 鈴鐺各部位在單位方格裡的位置 / The bell's parts inside a unit square.
constexpr qreal kBellLeft = 0.28;
constexpr qreal kBellRight = 0.72;
constexpr qreal kBellRimLeft = 0.16;
constexpr qreal kBellRimRight = 0.84;
constexpr qreal kBellTop = 0.16;
constexpr qreal kBellShoulder = 0.42;
constexpr qreal kBellWaist = 0.62;
constexpr qreal kBellRim = 0.74;
constexpr qreal kClapperY = 0.84;
constexpr qreal kClapperRadius = 0.08;
constexpr qreal kStrokeWidth = 0.08;
constexpr qreal kBadgeX = 0.8;
constexpr qreal kBadgeY = 0.24;
constexpr qreal kBadgeRadius = 0.17;

QUrl iconUrl(NotificationType type) {
    return QUrl(QStringLiteral("%1:%2").arg(QLatin1StringView(kIconScheme)).arg(static_cast<int>(type)));
}

QString paragraphs(const QString& text) {
    return text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"));
}

QPainterPath bellPath(qreal size) {
    QPainterPath path;
    const qreal middle = 0.5;
    path.moveTo(kBellRimLeft * size, kBellRim * size);
    path.lineTo(kBellLeft * size, kBellWaist * size);
    path.lineTo(kBellLeft * size, kBellShoulder * size);
    path.cubicTo(kBellLeft * size, kBellTop * size, kBellRight * size, kBellTop * size, kBellRight * size, kBellShoulder * size);
    path.lineTo(kBellRight * size, kBellWaist * size);
    path.lineTo(kBellRimRight * size, kBellRim * size);
    path.closeSubpath();
    path.addEllipse(QPointF(middle * size, kClapperY * size), kClapperRadius * size, kClapperRadius * size);
    return path;
}

/// 用調色盤的顏色畫鈴鐺，有未讀時加上強調色的圓點 / The bell in the palette's colours, with an accent dot when unread.
QIcon bellIcon(const QPalette& palette, bool unread) {
    const int size = uiUnit();
    const qreal ratio = qApp->devicePixelRatio();
    QPixmap pixmap(QSize(size, size) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(palette.color(QPalette::ButtonText), kStrokeWidth * size, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(bellPath(size));
    if (unread) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(palette.color(QPalette::Accent));
        painter.drawEllipse(QPointF(kBadgeX * size, kBadgeY * size), kBadgeRadius * size, kBadgeRadius * size);
    }
    painter.end();
    return QIcon(pixmap);
}

}  // namespace

NotificationsPanel::NotificationsPanel(NotificationCenter* center, QWidget* parent)
    : QWidget(parent), center_(center), view_(new QTextBrowser(this)) {
    setObjectName(QStringLiteral("NotificationsPanel"));
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    auto* markRead = new QToolButton(this);
    markRead->setText(tr("Mark All as Read"));
    markRead->setAutoRaise(true);
    auto* clear = new QToolButton(this);
    clear->setText(tr("Clear All"));
    clear->setAutoRaise(true);
    bar->addWidget(markRead);
    bar->addWidget(clear);
    bar->addStretch(1);
    view_->setOpenLinks(false);
    view_->setFrameShape(QFrame::NoFrame);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(view_, 1);
    connect(view_, &QTextBrowser::anchorClicked, this, &NotificationsPanel::onLink);
    if (center != nullptr) {
        connect(markRead, &QToolButton::clicked, center, &NotificationCenter::markAllRead);
        connect(clear, &QToolButton::clicked, center, &NotificationCenter::clear);
        connect(center, &NotificationCenter::changed, this, &NotificationsPanel::onChanged);
    }
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] {
        dirty_ = true;
        onChanged();
    });
}

void NotificationsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (dirty_) {
        render();
    }
    if (center_ != nullptr) {
        // 打開工具視窗就算看過了，鈴鐺熄掉；粗體留到下次變化 / Opening the window counts as seeing them, so the bell
        // goes out; the bold stays until the next change.
        holdRender_ = true;
        center_->markAllRead();
        holdRender_ = false;
    }
}

void NotificationsPanel::onChanged() {
    if (holdRender_) {
        return;
    }
    dirty_ = true;
    // 看不到的時候不重畫，打開時再畫 / No rendering while hidden; it happens when the window opens.
    if (isVisible()) {
        render();
    }
}

void NotificationsPanel::render() {
    dirty_ = false;
    if (center_ == nullptr || center_->log().entries().isEmpty()) {
        view_->setHtml(QStringLiteral("<p style=\"color:%1\">%2</p>")
                           .arg(palette().color(QPalette::PlaceholderText).name(), tr("No notifications").toHtmlEscaped()));
        return;
    }
    const QDate today = QDate::currentDate();
    QString html;
    std::optional<NotificationSection> section;
    for (const NotificationEntry& entry : center_->log().entries()) {
        const NotificationSection current = notificationSection(entry.time, today);
        if (section != current) {
            section = current;
            html += QStringLiteral("<h4>%1</h4>").arg(current == NotificationSection::Today ? tr("Today") : tr("Earlier"));
        }
        html += entryHtml(entry);
    }
    view_->setHtml(html);
    // 圖示在設定內容之後才放：換內容可能清掉文件的資源；圖片有寬高，排版不用等它
    // The icons are added after the content, which may clear the document's resources; the images carry their size,
    // so layout does not wait for them.
    QTextDocument* document = view_->document();
    for (const auto type : {NotificationType::Information, NotificationType::Warning, NotificationType::Error}) {
        document->addResource(QTextDocument::ImageResource, iconUrl(type), notificationIcon(type, style()).pixmap(uiUnit()));
    }
}

QString NotificationsPanel::entryHtml(const NotificationEntry& entry) const {
    const QLocale locale;
    const QDateTime local = entry.time.toLocalTime();
    const QString when = notificationSection(entry.time, QDate::currentDate()) == NotificationSection::Today
                             ? locale.toString(local.time(), QLocale::ShortFormat)
                             : locale.toString(local, QLocale::ShortFormat);
    QString title = entry.title.toHtmlEscaped();
    if (entry.count > 1) {
        title += QStringLiteral(" (%1)").arg(entry.count);
    }
    const QString weight = entry.read ? QStringLiteral("normal") : QStringLiteral("bold");
    QString html = QStringLiteral("<table width=\"100%\" cellspacing=\"2\"><tr><td width=\"%1\" valign=\"top\"><img src=\"%2\" width=\"%1\" height=\"%1\"></td>"
                                  "<td><span style=\"font-weight:%3\">%4</span> <span style=\"color:%5\">%6</span></td>"
                                  "<td align=\"right\" style=\"color:%5\">%7</td></tr>")
                       .arg(QString::number(uiUnit()), iconUrl(entry.type).toString(), weight, title,
                            palette().color(QPalette::PlaceholderText).name(), NotificationCenter::groupName(entry.group).toHtmlEscaped(), when);
    if (!entry.content.isEmpty()) {
        html += QStringLiteral("<tr><td></td><td colspan=\"2\">%1</td></tr>").arg(paragraphs(entry.content));
    }
    if (!entry.actions.isEmpty()) {
        QStringList links;
        for (qsizetype i = 0; i < entry.actions.size(); ++i) {
            links.append(QStringLiteral("<a href=\"%1:%2/%3\">%4</a>")
                             .arg(QLatin1StringView(kActionScheme), QString::number(entry.id), QString::number(i),
                                  entry.actions.at(i).label.toHtmlEscaped()));
        }
        html += QStringLiteral("<tr><td></td><td colspan=\"2\">%1</td></tr>").arg(links.join(QStringLiteral("&nbsp;&nbsp;&nbsp;")));
    }
    return html + QStringLiteral("</table>");
}

void NotificationsPanel::onLink(const QUrl& link) {
    if (center_ == nullptr || link.scheme() != QLatin1StringView(kActionScheme)) {
        return;
    }
    const QStringList parts = link.path().split(u'/');
    bool idOk = false;
    bool indexOk = false;
    const quint64 id = parts.value(0).toULongLong(&idOk);
    const int index = parts.value(1).toInt(&indexOk);
    if (idOk && indexOk) {
        center_->runAction(id, index);
    }
}

NotificationBell::NotificationBell(NotificationCenter* center, QWidget* parent) : QToolButton(parent), center_(center) {
    setObjectName(QStringLiteral("NotificationBell"));
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    if (center != nullptr) {
        connect(center, &NotificationCenter::unreadChanged, this, &NotificationBell::refresh);
    }
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &NotificationBell::refresh);
    refresh();
}

void NotificationBell::refresh() {
    const int unread = center_ != nullptr ? center_->unreadCount() : 0;
    setIcon(bellIcon(palette(), unread > 0));
    setText(unread > 0 ? QString::number(unread) : QString());
    const QString tip = unread > 0 ? tr("Notifications: %1 unread").arg(unread) : tr("Notifications");
    setToolTip(tip);
    setAccessibleName(tip);
}

NotificationsSettingsPage::NotificationsSettingsPage(QWidget* parent) : SettingsPage(parent) {
    auto* layout = new QVBoxLayout(this);
    auto* note = new QLabel(tr("How each group's notifications appear. A group is listed once it has posted a notification."), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* form = new QFormLayout;
    const NotificationPolicies& policies = NotificationCenter::policies();
    const QStringList groups = policies.groups();
    for (const QString& group : groups) {
        auto* choice = new QComboBox(this);
        choice->addItem(tr("Balloon"), static_cast<int>(NotificationDisplay::Balloon));
        choice->addItem(tr("No popup"), static_cast<int>(NotificationDisplay::NoPopup));
        choice->addItem(tr("Tool window only"), static_cast<int>(NotificationDisplay::ToolWindowOnly));
        choice->setCurrentIndex(choice->findData(static_cast<int>(policies.display(group))));
        form->addRow(NotificationCenter::groupName(group), choice);
        choices_.insert(group, choice);
    }
    if (groups.isEmpty()) {
        form->addRow(new QLabel(tr("No notifications have been posted yet."), this));
    }
    layout->addLayout(form);
    layout->addStretch(1);
}

QString NotificationsSettingsPage::title() const {
    return tr("Notifications");
}

void NotificationsSettingsPage::apply() {
    NotificationPolicies& policies = NotificationCenter::policies();
    for (auto it = choices_.cbegin(); it != choices_.cend(); ++it) {
        policies.setDisplay(it.key(), static_cast<NotificationDisplay>(it.value()->currentData().toInt()));
    }
    NotificationCenter::savePolicies();
}

}  // namespace je
