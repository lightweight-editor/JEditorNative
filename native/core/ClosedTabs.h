#pragma once

#include <QList>
#include <QString>
#include <QMap>
#include <QVariant>

#include <functional>
#include <optional>

namespace je {

/// 關掉的一個檔案分頁：路徑與它的編輯器狀態（游標、捲動、摺疊）。
/// One closed file tab: its path and its editor state (caret, scroll, folds).
struct ClosedTab {
    QString path;
    QVariantMap state;
};

/// PyCharm 的 Reopen Closed Tab：最近關掉的檔案分頁，最新的在最上面，數量有上限。
/// 同一個檔案只留最後一次關掉的那筆，重開時跳過已經不能開的檔案（被刪掉或已經開著）。
/// PyCharm's Reopen Closed Tab: the most recently closed file tabs, newest on top, bounded in size.
/// A file keeps only its latest closing; reopening skips files that can no longer be opened (deleted
/// or already open).
class ClosedTabStack {
public:
    static constexpr qsizetype kLimit = 20;

    /// 記下剛關掉的分頁；沒有路徑的分頁不記 / Record a tab just closed; a tab without a path is ignored.
    void push(const ClosedTab& tab);

    /// 取出最新、canReopen 接受的那筆；途中不接受的會被丟掉。
    /// Take the newest entry canReopen accepts; the rejected ones met on the way are dropped.
    std::optional<ClosedTab> pop(const std::function<bool(const QString&)>& canReopen);

    bool isEmpty() const { return tabs_.isEmpty(); }
    qsizetype size() const { return tabs_.size(); }
    void clear() { tabs_.clear(); }

private:
    QList<ClosedTab> tabs_;
};

}  // namespace je
