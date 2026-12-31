#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 工具視窗在主視窗的哪一側 / Which side of the main window a tool window belongs to.
enum class ToolSide { Left, Bottom, Right };

/// 每個工具視窗放在哪一側、是否固定顯示在圖示列上，以及排列順序。只記和預設不同的地方，
/// 以後調整預設值時，沒改過的使用者會跟著更新。
/// Where each tool window goes, whether its button always shows on the stripe, and the order. Only the
/// differences from the defaults are saved, so users who changed nothing follow later defaults.
class ToolWindowLayout {
public:
    explicit ToolWindowLayout(const QStringList& saved = {});

    ToolSide side(const QString& id) const;
    bool isPinned(const QString& id) const;
    /// 圖示列順序，未知 id 排在最後 / Stripe order, with unknown ids last.
    int order(const QString& id) const;

    /// 圖示列選單可切換下方與右側。拖曳後的實際位置由 Qt 另存。
    /// The stripe menu switches between bottom and right. Qt saves dragged positions separately.
    void setSide(const QString& id, ToolSide side);
    void setPinned(const QString& id, bool pinned);

    QStringList save() const;

private:
    struct Place {
        QString id;
        ToolSide side = ToolSide::Bottom;
        bool pinned = false;
    };

    static const QList<Place>& defaults();
    static Place defaultPlace(const QString& id);
    const Place* find(const QString& id) const;
    Place& change(const QString& id);

    QList<Place> changed_;
};

}  // namespace je
