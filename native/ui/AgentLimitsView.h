#pragma once

#include "core/AgentLimits.h"

#include <QAbstractButton>
#include <QWidget>

class QGridLayout;
class QLabel;
class QToolButton;

namespace je {

class AgentLimitWatch;

/// 代理的簡單標記，單色，跟著主題變；不是它們的商標。沒有專屬圖形的用名稱開頭的字母
/// A simple mark for an agent, in one colour that follows the theme. These are not their logos. An agent without a shape of its own gets
/// its initials.
void paintAgentMark(QPainter* painter, const QString& agent, const QRectF& rect, const QColor& color);

/// 「5 小時：剩 72%，14:30 重置」，每個額度一行 / "5 hours: 72% left, resets 14:30", one line for each limit.
QString quotaDetails(const AgentQuota& quota);

/// 一條剩餘量：顏色隨著變少而變成警告與錯誤，底色是同一個顏色的淺色 / What is left as a bar. Its colour turns to warning and error as it gets
/// low, over a faint track of the same colour.
class AgentLimitBar final : public QWidget {
    Q_OBJECT

public:
    explicit AgentLimitBar(double left, QWidget* parent = nullptr);
    double left() const { return left_; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double left_;
};

/// 代理視窗最上面：每個代理一個圖示，外圈是它最少的那個額度，旁邊是每個額度的橫條、百分比與重置時間。
/// The top of the Agents window: a mark for each agent, ringed by the limit that has the least left, and beside it every limit with a bar,
/// a percentage and the time of its reset.
class AgentLimitsView final : public QWidget {
    Q_OBJECT

public:
    explicit AgentLimitsView(AgentLimitWatch* watch, QWidget* parent = nullptr);

signals:
    /// 使用者想讓 Claude Code 隨時回報 / The user wants Claude Code to report all the time.
    void claudeLimitsRequested();

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void rebuild();
    void addQuota(const AgentQuota& quota);

    AgentLimitWatch* watch_;
    QWidget* rows_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QToolButton* claude_;
    QToolButton* antigravity_;
    QLabel* problem_;
};

/// 狀態列上的精簡版：圖示、短橫條、百分比，每個代理一組，剩最少的在前。放不下時只留前面的。
/// The short form in the status bar: a mark, a small bar and a percentage for each agent, the one with the least left first. Where there is
/// no room, only the first ones stay.
class AgentLimitStrip final : public QAbstractButton {
    Q_OBJECT

public:
    explicit AgentLimitStrip(AgentLimitWatch* watch, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void showQuotas();
    int itemWidth() const;

    AgentLimitWatch* watch_;
};

}  // namespace je
