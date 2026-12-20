#include "core/Notifications.h"

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr QChar kFieldSeparator = u'\t';

bool coalesces(const NotificationEntry& entry, const Notification& notification, const QDateTime& now) {
    if (entry.group != notification.group || entry.title != notification.title) {
        return false;
    }
    const qint64 age = entry.time.msecsTo(now);
    return age >= 0 && age <= NotificationLog::kCoalesceMs;
}

}  // namespace

bool resolveSticky(const Notification& notification) {
    return notification.sticky.value_or(notification.type != NotificationType::Information);
}

NotificationPostResult NotificationLog::add(Notification notification, NotificationDisplay display, const QDateTime& now) {
    // 「不跳出」的群組照樣記錄，只是不算未讀，鈴鐺不會一直亮
    // A "no popup" group is still logged, only not as unread, so the bell does not light up for it.
    const bool read = display == NotificationDisplay::NoPopup;
    const bool balloon = display == NotificationDisplay::Balloon;
    const auto match = std::find_if(entries_.begin(), entries_.end(),
                                     [&](const NotificationEntry& entry) { return coalesces(entry, notification, now); });
    if (match != entries_.end()) {
        NotificationEntry merged = std::move(*match);
        entries_.erase(match);
        merged.type = notification.type;
        merged.content = std::move(notification.content);
        merged.sticky = resolveSticky(notification);
        merged.actions = std::move(notification.actions);
        merged.time = now;
        ++merged.count;
        merged.read = merged.read && read;
        entries_.prepend(std::move(merged));
        return {entries_.first().id, true, balloon};
    }
    NotificationEntry entry;
    entry.id = ++nextId_;
    entry.group = std::move(notification.group);
    entry.type = notification.type;
    entry.title = std::move(notification.title);
    entry.content = std::move(notification.content);
    entry.sticky = resolveSticky(notification);
    entry.actions = std::move(notification.actions);
    entry.time = now;
    entry.read = read;
    entries_.prepend(std::move(entry));
    if (entries_.size() > capacity_) {
        entries_.resize(capacity_);
    }
    return {entries_.first().id, false, balloon};
}

const NotificationEntry* NotificationLog::find(quint64 id) const {
    const auto match = std::find_if(entries_.begin(), entries_.end(), [id](const NotificationEntry& entry) { return entry.id == id; });
    return match == entries_.end() ? nullptr : &*match;
}

int NotificationLog::unreadCount() const {
    return static_cast<int>(std::count_if(entries_.begin(), entries_.end(), [](const NotificationEntry& entry) { return !entry.read; }));
}

bool NotificationLog::markRead(quint64 id) {
    for (NotificationEntry& entry : entries_) {
        if (entry.id == id) {
            return !std::exchange(entry.read, true);
        }
    }
    return false;
}

bool NotificationLog::markAllRead() {
    bool changed = false;
    for (NotificationEntry& entry : entries_) {
        changed = !std::exchange(entry.read, true) || changed;
    }
    return changed;
}

bool NotificationLog::remove(quint64 id) {
    return entries_.removeIf([id](const NotificationEntry& entry) { return entry.id == id; }) > 0;
}

NotificationSection notificationSection(const QDateTime& time, const QDate& today) {
    return time.toLocalTime().date() == today ? NotificationSection::Today : NotificationSection::Earlier;
}

NotificationDisplay NotificationPolicies::display(const QString& group) const {
    return displays_.value(group, NotificationDisplay::Balloon);
}

void NotificationPolicies::setDisplay(const QString& group, NotificationDisplay display) {
    if (!group.isEmpty()) {
        displays_.insert(group, display);
    }
}

bool NotificationPolicies::registerGroup(const QString& group) {
    if (group.isEmpty() || displays_.contains(group)) {
        return false;
    }
    displays_.insert(group, NotificationDisplay::Balloon);
    return true;
}

QStringList NotificationPolicies::groups() const {
    QStringList names = displays_.keys();
    names.sort(Qt::CaseInsensitive);
    return names;
}

QStringList NotificationPolicies::encode() const {
    QStringList lines;
    for (const QString& group : groups()) {
        lines.append(notificationDisplayId(displays_.value(group)) + kFieldSeparator + group);
    }
    return lines;
}

NotificationPolicies NotificationPolicies::decode(const QStringList& lines) {
    NotificationPolicies policies;
    for (const QString& line : lines) {
        const qsizetype separator = line.indexOf(kFieldSeparator);
        if (separator <= 0) {
            continue;
        }
        // 看不懂的顯示方式（較新版本寫的）當成泡泡，群組照樣保留 / An unknown display (from a newer version) reads
        // as a balloon and the group is still kept.
        const auto display = parseNotificationDisplay(line.left(separator));
        policies.setDisplay(line.mid(separator + 1), display.value_or(NotificationDisplay::Balloon));
    }
    return policies;
}

QString notificationDisplayId(NotificationDisplay display) {
    switch (display) {
    case NotificationDisplay::NoPopup:
        return QStringLiteral("none");
    case NotificationDisplay::ToolWindowOnly:
        return QStringLiteral("toolWindow");
    case NotificationDisplay::Balloon:
        break;
    }
    return QStringLiteral("balloon");
}

std::optional<NotificationDisplay> parseNotificationDisplay(const QString& id) {
    for (const auto display : {NotificationDisplay::Balloon, NotificationDisplay::NoPopup, NotificationDisplay::ToolWindowOnly}) {
        if (notificationDisplayId(display) == id) {
            return display;
        }
    }
    return std::nullopt;
}

}  // namespace je
