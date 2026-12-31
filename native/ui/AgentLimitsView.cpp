#include "ui/AgentLimitsView.h"

#include "core/AgentLimitWatch.h"
#include "ui/ElidingLabel.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QContextMenuEvent>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace je {

namespace {

constexpr int kMinutesPerHour = 60;
constexpr int kMinutesPerDay = 24 * 60;
constexpr double kPercent = 100;
// 剩這麼少時提醒 / From here on it is called low.
constexpr double kLow = 20;
constexpr double kNearlyGone = 5;
constexpr float kTrackAlpha = 0.22F;
constexpr double kGrid = 24;
constexpr double kMarkStroke = 2;
constexpr int kBarHeight = 6;
constexpr int kBarWidth = 60;
constexpr int kNarrowLabel = 48;
constexpr int kRingSize = 34;
constexpr double kRingStroke = 3;
constexpr double kMarkShare = 0.5;
constexpr int kStripMark = 14;
constexpr int kStripBar = 32;
constexpr int kStripGap = 4;
constexpr int kStripMargin = 6;

QColor limitColor(double left) {
    return toneColor(left <= kNearlyGone ? IconTone::Error : left <= kLow ? IconTone::Warning : IconTone::Accent);
}

QColor faint(QColor color) {
    color.setAlphaF(kTrackAlpha);
    return color;
}

/// 無條件捨去，才不會把快用完的說成還有 / Rounded down, so that what is nearly gone is not called available.
int wholePercent(double left) {
    return static_cast<int>(std::floor(left));
}

QString percentText(double left) {
    return QStringLiteral("%1%").arg(wholePercent(left));
}

void paintBar(QPainter* painter, const QRectF& rect, double left) {
    const QColor color = limitColor(left);
    const double radius = rect.height() / 2;
    painter->setPen(Qt::NoPen);
    painter->setBrush(faint(color));
    painter->drawRoundedRect(rect, radius, radius);
    if (left > 0) {
        QRectF fill = rect;
        fill.setWidth(std::max(rect.width() * left / kPercent, rect.height()));
        painter->setBrush(color);
        painter->drawRoundedRect(fill, radius, radius);
    }
}

QString windowText(const AgentLimit& limit) {
    const QString window = limit.windowMinutes % kMinutesPerDay == 0 ? AgentLimitsView::tr("%1 days").arg(limit.windowMinutes / kMinutesPerDay)
                                                                     : AgentLimitsView::tr("%1 hours").arg(limit.windowMinutes / kMinutesPerHour);
    return limit.pool.isEmpty() ? window : window + QStringLiteral(" · ") + limit.pool;
}

QString shortTime(const QDateTime& time) {
    const QDateTime local = time.toLocalTime();
    const QLocale locale;
    return local.date() == QDate::currentDate() ? locale.toString(local.time(), QLocale::ShortFormat) : locale.toString(local, QStringLiteral("M/d ")) + locale.toString(local.time(), QLocale::ShortFormat);
}

QString resetText(const AgentLimit& limit) {
    return limit.resetsAt.isValid() ? AgentLimitsView::tr("resets %1").arg(shortTime(limit.resetsAt)) : QString();
}

/// 欄位很窄：一天之內是時間，一週之內是星期幾 / For a narrow column: the time within a day, the weekday within a week.
QString briefTime(const QDateTime& time) {
    constexpr qint64 kSecondsPerDay = 24 * 60 * 60;
    constexpr qint64 kWeekdayDays = 6;
    const QDateTime local = time.toLocalTime();
    const qint64 away = std::abs(QDateTime::currentDateTime().secsTo(local));
    return QLocale().toString(local, away < kSecondsPerDay ? QStringLiteral("HH:mm") : away < kWeekdayDays * kSecondsPerDay ? QStringLiteral("ddd") : QStringLiteral("M/d"));
}

QPointF onCircle(double degrees, double radius) {
    const double angle = degrees * std::numbers::pi / 180;
    return {kGrid / 2 + radius * std::cos(angle), kGrid / 2 + radius * std::sin(angle)};
}

QPainterPath burst() {
    constexpr int kRays = 8;
    QPainterPath path;
    for (int ray = 0; ray < kRays; ++ray) {
        path.moveTo(onCircle(ray * 360.0 / kRays, 3));
        path.lineTo(onCircle(ray * 360.0 / kRays, 10));
    }
    return path;
}

QPainterPath prompt() {
    constexpr int kSides = 6;
    QPainterPath path;
    path.moveTo(onCircle(-90, 10));
    for (int side = 1; side < kSides; ++side) {
        path.lineTo(onCircle(-90 + side * 360.0 / kSides, 10));
    }
    path.closeSubpath();
    path.moveTo(9, 9);
    path.lineTo(12, 12);
    path.lineTo(9, 15);
    path.moveTo(13, 15);
    path.lineTo(16, 15);
    return path;
}

QPainterPath star() {
    constexpr int kPoints = 4;
    QPainterPath path;
    path.moveTo(onCircle(-90, 10));
    for (int point = 1; point <= kPoints; ++point) {
        path.quadTo({kGrid / 2, kGrid / 2}, onCircle(-90 + point * 360.0 / kPoints, 10));
    }
    return path;
}

QPainterPath arch() {
    QPainterPath path;
    path.moveTo(3, 20);
    path.cubicTo(8, 20, 8, 4, 12, 4);
    path.cubicTo(16, 4, 16, 20, 21, 20);
    return path;
}

QPainterPath goggles() {
    QPainterPath path;
    path.addRoundedRect(QRectF(3, 7, 18, 11), 5, 5);
    path.moveTo(9, 11);
    path.lineTo(9, 14);
    path.moveTo(15, 11);
    path.lineTo(15, 14);
    return path;
}

QPainterPath markOf(const QString& agent) {
    using Draw = QPainterPath (*)();
    static constexpr std::pair<const char*, Draw> kMarks[] = {{kClaudeCode, burst}, {kCodex, prompt}, {kGemini, star}, {kAntigravity, arch}, {kCopilot, goggles}};
    for (const auto& [name, draw] : kMarks) {
        if (agent == QLatin1StringView(name)) {
            return draw();
        }
    }
    return {};
}

/// 圖示與外圈；外圈從正上方開始，順時針是還剩的 / The mark with its ring, which starts at the top and goes clockwise as far as there is something left.
class LimitRing final : public QWidget {
public:
    LimitRing(const AgentQuota& quota, QWidget* parent) : QWidget(parent), agent_(quota.agent), left_(quota.tightest().left()) {
        setFixedSize(scaled(kRingSize), scaled(kRingSize));
        setToolTip(quotaDetails(quota));
        setAccessibleName(toolTip());
    }

protected:
    void paintEvent(QPaintEvent*) override {
        constexpr int kTop = 90 * 16;
        constexpr double kWhole = 360 * 16;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const double stroke = scaled(static_cast<int>(kRingStroke));
        const QRectF ring = QRectF(rect()).adjusted(stroke, stroke, -stroke, -stroke);
        const QColor color = limitColor(left_);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(faint(color), stroke));
        painter.drawEllipse(ring);
        painter.setPen(QPen(color, stroke, Qt::SolidLine, Qt::RoundCap));
        if (left_ > 0) {
            painter.drawArc(ring, kTop, -qRound(kWhole * left_ / kPercent));
        }
        const double size = width() * kMarkShare;
        paintAgentMark(&painter, agent_, {(width() - size) / 2, (height() - size) / 2, size, size}, toneColor(IconTone::Normal));
    }

private:
    QString agent_;
    double left_;
};

}  // namespace

void paintAgentMark(QPainter* painter, const QString& agent, const QRectF& rect, const QColor& color) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->translate(rect.topLeft());
    painter->scale(rect.width() / kGrid, rect.height() / kGrid);
    const QPainterPath mark = markOf(agent);
    painter->setPen(QPen(color, kMarkStroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    if (!mark.isEmpty()) {
        painter->drawPath(mark);
    } else {
        constexpr int kLetterHeight = 16;
        QFont font = painter->font();
        font.setPixelSize(kLetterHeight);
        font.setBold(true);
        painter->setFont(font);
        painter->drawText(QRectF(0, 0, kGrid, kGrid), Qt::AlignCenter, agent.first(std::min<qsizetype>(agent.size(), 2)));
    }
    painter->restore();
}

QString quotaDetails(const AgentQuota& quota) {
    QStringList lines{quota.agent};
    for (const AgentLimit& limit : quota.windows) {
        QString line = AgentLimitsView::tr("%1: %2% left").arg(windowText(limit)).arg(wholePercent(limit.left()));
        if (limit.resetsAt.isValid()) {
            line += QStringLiteral(", ") + resetText(limit);
        }
        lines.append(limit.stale ? AgentLimitsView::tr("%1 (as of %2)").arg(line, shortTime(limit.seen)) : line);
    }
    return lines.join(u'\n');
}

AgentLimitBar::AgentLimitBar(double left, QWidget* parent) : QWidget(parent), left_(left) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(percentText(left));
    setMinimumWidth(scaled(kBarWidth));
}

QSize AgentLimitBar::sizeHint() const {
    return {scaled(kBarWidth), scaled(kBarHeight)};
}

void AgentLimitBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    paintBar(&painter, rect(), left_);
}

AgentLimitsView::AgentLimitsView(AgentLimitWatch* watch, QWidget* parent)
    : QWidget(parent), watch_(watch), claude_(new QToolButton(this)), antigravity_(new QToolButton(this)), problem_(new QLabel(this)) {
    setObjectName(QStringLiteral("agentLimits"));
    claude_->setObjectName(QStringLiteral("claudeLimits"));
    antigravity_->setObjectName(QStringLiteral("antigravityLimits"));
    antigravity_->setText(tr("Show Antigravity's limits"));
    antigravity_->setToolTip(tr("Runs \"agy usage\" every 10 minutes. It asks Google with your sign-in and uses no tokens."));
    problem_->setObjectName(QStringLiteral("limitProblem"));
    problem_->setWordWrap(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    for (QToolButton* button : {claude_, antigravity_}) {
        layout->addWidget(button);
    }
    layout->addWidget(problem_);
    connect(claude_, &QToolButton::clicked, this, &AgentLimitsView::claudeLimitsRequested);
    connect(antigravity_, &QToolButton::clicked, watch_, [this] { watch_->setAsksAntigravity(true); });
    connect(watch_, &AgentLimitWatch::changed, this, &AgentLimitsView::rebuild);
    rebuild();
}

void AgentLimitsView::rebuild() {
    delete rows_;
    rows_ = new QWidget(this);
    grid_ = new QGridLayout(rows_);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(2 * toolBarSpacing());
    grid_->setVerticalSpacing(toolBarSpacing() / 2);
    const QList<AgentQuota>& quotas = watch_->quotas();
    for (const AgentQuota& quota : quotas) {
        addQuota(quota);
    }
    static_cast<QVBoxLayout*>(layout())->insertWidget(0, rows_);
    rows_->setVisible(!quotas.isEmpty());
    const auto claude = std::find_if(quotas.cbegin(), quotas.cend(), [](const AgentQuota& each) {
        return each.agent == QLatin1StringView(kClaudeCode);
    });
    const bool hasReport = claude != quotas.cend();
    const bool current = hasReport && claude->windows.first().windowMinutes == 5 * kMinutesPerHour
                         && std::none_of(claude->windows.cbegin(), claude->windows.cend(), [](const AgentLimit& limit) { return limit.stale; });
    claude_->setText(hasReport ? tr("Keep Claude Code's Limits Current…") : tr("Show Claude Code's limits…"));
    claude_->setVisible((hasReport || watch_->usesClaude()) && !current && !watch_->isClaudeConnected());
    antigravity_->setVisible(watch_->hasAntigravity() && !watch_->asksAntigravity());
    problem_->setText(watch_->antigravityProblem());
    problem_->setVisible(watch_->asksAntigravity() && !problem_->text().isEmpty());
    // 什麼都沒有時不留空白 / No empty space when there is nothing to show.
    setVisible(!quotas.isEmpty() || !claude_->isHidden() || !antigravity_->isHidden() || !problem_->isHidden());
}

void AgentLimitsView::addQuota(const AgentQuota& quota) {
    enum Column { Ring, Window, Bar, Percent, Reset, ColumnCount };
    const int first = grid_->rowCount();
    auto* name = new QLabel(quota.agent, rows_);
    QFont strong = name->font();
    strong.setBold(true);
    name->setFont(strong);
    grid_->addWidget(new LimitRing(quota, rows_), first, Ring, static_cast<int>(quota.windows.size()) + 1, 1, Qt::AlignTop);
    grid_->addWidget(name, first, Window, 1, ColumnCount - Window);
    int row = first;
    for (const AgentLimit& limit : quota.windows) {
        ++row;
        auto* percent = new QLabel(percentText(limit.left()), rows_);
        percent->setObjectName(QStringLiteral("limitPercent"));
        percent->setAccessibleName(tr("%1% left").arg(wholePercent(limit.left())));
        const QString details = quotaDetails({quota.agent, {limit}});
        auto* bar = new AgentLimitBar(limit.left(), rows_);
        const QString when = limit.stale ? tr("as of %1").arg(shortTime(limit.seen))
                            : limit.resetsAt.isValid() ? tr("resets %1").arg(briefTime(limit.resetsAt)) : QString();
        auto* window = new ElidingLabel(windowText(limit), rows_);
        window->setMinimumWidth(std::min(scaled(kNarrowLabel), window->sizeHint().width()));
        window->setEnabled(false);
        auto* reset = new QLabel(when, rows_);
        reset->setEnabled(false);
        for (QWidget* widget : std::initializer_list<QWidget*>{window, percent, bar, reset}) {
            widget->setToolTip(details);
        }
        grid_->addWidget(window, row, Window);
        grid_->addWidget(bar, row, Bar, Qt::AlignVCenter);
        grid_->addWidget(percent, row, Percent, Qt::AlignRight | Qt::AlignVCenter);
        grid_->addWidget(reset, row, Reset);
    }
    grid_->setColumnStretch(Bar, 1);
}

void AgentLimitsView::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);
    if (watch_->usesClaude()) {
        menu.addAction(tr("Keep Claude Code's Limits Current…"), this, &AgentLimitsView::claudeLimitsRequested);
    }
    if (watch_->hasAntigravity()) {
        QAction* ask = menu.addAction(tr("Ask Antigravity for Its Limits"));
        ask->setCheckable(true);
        ask->setChecked(watch_->asksAntigravity());
        connect(ask, &QAction::toggled, watch_, &AgentLimitWatch::setAsksAntigravity);
    }
    if (!menu.isEmpty()) {
        menu.exec(event->globalPos());
    }
}

AgentLimitStrip::AgentLimitStrip(AgentLimitWatch* watch, QWidget* parent) : QAbstractButton(parent), watch_(watch) {
    setObjectName(QStringLiteral("AgentLimitStrip"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    setAttribute(Qt::WA_Hover);
    // 和狀態列的其他按鈕一樣，按了不搶走編輯器的焦點 / Like the other buttons there, a click does not take the focus from the editor.
    setFocusPolicy(Qt::TabFocus);
    connect(watch_, &AgentLimitWatch::changed, this, &AgentLimitStrip::showQuotas);
    showQuotas();
}

void AgentLimitStrip::showQuotas() {
    QStringList details;
    for (const AgentQuota& quota : watch_->quotas()) {
        details.append(quotaDetails(quota));
    }
    setToolTip(details.join(QStringLiteral("\n\n")));
    setAccessibleName(tr("Left of your agents' plans"));
    setAccessibleDescription(details.join(QStringLiteral("; ")));
    setVisible(!details.isEmpty());
    updateGeometry();
    update();
}

int AgentLimitStrip::itemWidth() const {
    return scaled(kStripMark) + scaled(kStripBar) + fontMetrics().horizontalAdvance(percentText(kPercent)) + 2 * scaled(kStripGap) + 2 * scaled(kStripMargin);
}

QSize AgentLimitStrip::sizeHint() const {
    return {itemWidth() * static_cast<int>(watch_->quotas().size()), fontMetrics().height()};
}

QSize AgentLimitStrip::minimumSizeHint() const {
    return {watch_->quotas().isEmpty() ? 0 : itemWidth(), fontMetrics().height()};
}

void AgentLimitStrip::changeEvent(QEvent* event) {
    QAbstractButton::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        updateGeometry();
    }
}

void AgentLimitStrip::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (isDown() || underMouse() || hasFocus()) {
        painter.fillRect(rect(), isDown() ? currentTheme().pressed : currentTheme().hover);
    }
    const qsizetype fitting = std::min<qsizetype>(watch_->quotas().size(), width() / std::max(itemWidth(), 1));
    double x = 0;
    for (const AgentQuota& quota : watch_->quotas().first(fitting)) {
        const double left = quota.tightest().left();
        const double middle = height() / 2.0;
        double at = x + scaled(kStripMargin);
        paintAgentMark(&painter, quota.agent, {at, middle - scaled(kStripMark) / 2.0, double(scaled(kStripMark)), double(scaled(kStripMark))}, toneColor(IconTone::Normal));
        at += scaled(kStripMark) + scaled(kStripGap);
        paintBar(&painter, {at, middle - scaled(kBarHeight) / 2.0, double(scaled(kStripBar)), double(scaled(kBarHeight))}, left);
        at += scaled(kStripBar) + scaled(kStripGap);
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(QRectF(at, 0, x + itemWidth() - at, height()), Qt::AlignLeft | Qt::AlignVCenter, percentText(left));
        x += itemWidth();
    }
}

}  // namespace je
