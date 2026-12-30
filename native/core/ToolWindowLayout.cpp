#include "core/ToolWindowLayout.h"

#include <algorithm>

namespace je {

namespace {

constexpr QChar kFieldSeparator = u':';
constexpr int kFieldCount = 3;
const QString kBottom = QStringLiteral("bottom");
const QString kRight = QStringLiteral("right");
const QString kLeft = QStringLiteral("left");
const QString kPinned = QStringLiteral("pinned");
const QString kUnpinned = QStringLiteral("unpinned");

QString sideName(ToolSide side) {
    return side == ToolSide::Left ? kLeft : side == ToolSide::Right ? kRight : kBottom;
}

}  // namespace

const QList<ToolWindowLayout::Place>& ToolWindowLayout::defaults() {
    // 常用的固定在圖示列上，其餘在「更多」選單，打開時才出現按鈕
    // The everyday ones stay on the stripes; the others live in the More menu and get a button while open.
    static const QList<Place> places = {
        {QStringLiteral("project"), ToolSide::Left, true},
        {QStringLiteral("commit"), ToolSide::Left, true},
        {QStringLiteral("structure"), ToolSide::Left, true},
        {QStringLiteral("bookmarks"), ToolSide::Left, false},
        {QStringLiteral("find"), ToolSide::Bottom, false},
        {QStringLiteral("usages"), ToolSide::Bottom, false},
        {QStringLiteral("hierarchy"), ToolSide::Bottom, false},
        {QStringLiteral("todo"), ToolSide::Bottom, false},
        {QStringLiteral("tasks"), ToolSide::Bottom, false},
        {QStringLiteral("coverage"), ToolSide::Bottom, false},
        {QStringLiteral("profiler"), ToolSide::Bottom, false},
        {QStringLiteral("charts"), ToolSide::Bottom, false},
        {QStringLiteral("diagram"), ToolSide::Bottom, false},
        {QStringLiteral("jsonPath"), ToolSide::Bottom, false},
        {QStringLiteral("microPython"), ToolSide::Bottom, false},
        {QStringLiteral("remoteHosts"), ToolSide::Bottom, false},
        {QStringLiteral("pullRequests"), ToolSide::Bottom, false},
        {QStringLiteral("http"), ToolSide::Bottom, false},
        {QStringLiteral("services"), ToolSide::Bottom, false},
        {QStringLiteral("database"), ToolSide::Bottom, false},
        {QStringLiteral("packages"), ToolSide::Bottom, false},
        {QStringLiteral("log"), ToolSide::Bottom, false},
        {QStringLiteral("review"), ToolSide::Bottom, true},
        {QStringLiteral("run"), ToolSide::Bottom, true},
        {QStringLiteral("debug"), ToolSide::Bottom, true},
        {QStringLiteral("tests"), ToolSide::Bottom, true},
        {QStringLiteral("terminal"), ToolSide::Bottom, true},
        {QStringLiteral("problems"), ToolSide::Bottom, true},
        {QStringLiteral("git"), ToolSide::Bottom, true},
        {QStringLiteral("agents"), ToolSide::Right, true},
        {QStringLiteral("assistant"), ToolSide::Right, true},
        {QStringLiteral("notifications"), ToolSide::Right, true},
        {QStringLiteral("endpoints"), ToolSide::Right, false},
        {QStringLiteral("learn"), ToolSide::Right, false},
        {QStringLiteral("plots"), ToolSide::Right, false},
        {QStringLiteral("dataView"), ToolSide::Right, false},
    };
    return places;
}

ToolWindowLayout::ToolWindowLayout(const QStringList& saved) {
    for (const QString& line : saved) {
        const QStringList fields = line.split(kFieldSeparator);
        if (fields.size() != kFieldCount || fields.at(0).isEmpty()) {
            continue;
        }
        const QString& id = fields.at(0);
        setPinned(id, fields.at(2) == kPinned);
        setSide(id, fields.at(1) == kRight ? ToolSide::Right : ToolSide::Bottom);
    }
}

ToolWindowLayout::Place ToolWindowLayout::defaultPlace(const QString& id) {
    const auto& places = defaults();
    const auto found = std::find_if(places.cbegin(), places.cend(), [&id](const Place& place) { return place.id == id; });
    return found != places.cend() ? *found : Place{id};
}

const ToolWindowLayout::Place* ToolWindowLayout::find(const QString& id) const {
    const auto found = std::find_if(changed_.cbegin(), changed_.cend(), [&id](const Place& place) { return place.id == id; });
    return found != changed_.cend() ? &*found : nullptr;
}

ToolWindowLayout::Place& ToolWindowLayout::change(const QString& id) {
    const auto found = std::find_if(changed_.begin(), changed_.end(), [&id](const Place& place) { return place.id == id; });
    if (found != changed_.end()) {
        return *found;
    }
    changed_.append(defaultPlace(id));
    return changed_.last();
}

ToolSide ToolWindowLayout::side(const QString& id) const {
    const Place* place = find(id);
    return place != nullptr ? place->side : defaultPlace(id).side;
}

bool ToolWindowLayout::isPinned(const QString& id) const {
    const Place* place = find(id);
    return place != nullptr ? place->pinned : defaultPlace(id).pinned;
}

int ToolWindowLayout::order(const QString& id) const {
    const auto& places = defaults();
    const auto found = std::find_if(places.cbegin(), places.cend(), [&id](const Place& place) { return place.id == id; });
    return static_cast<int>(found - places.cbegin());
}

void ToolWindowLayout::setSide(const QString& id, ToolSide side) {
    if (side != ToolSide::Left && defaultPlace(id).side != ToolSide::Left) {
        change(id).side = side;
    }
}

void ToolWindowLayout::setPinned(const QString& id, bool pinned) {
    change(id).pinned = pinned;
}

QStringList ToolWindowLayout::save() const {
    QStringList lines;
    for (const Place& place : changed_) {
        const Place original = defaultPlace(place.id);
        if (place.side != original.side || place.pinned != original.pinned) {
            lines.append(QStringList{place.id, sideName(place.side), place.pinned ? kPinned : kUnpinned}.join(kFieldSeparator));
        }
    }
    return lines;
}

}  // namespace je
