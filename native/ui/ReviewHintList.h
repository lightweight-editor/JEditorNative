#pragma once

#include "core/ReviewHints.h"

#include <QWidget>

class QLabel;
class QListWidget;

namespace je {

/// 差異上方的提示：每則一行，寫出原因，按下就移到那裡。沒有提示時不佔位置。
/// The hints above a difference: one line each with its reason, leading to the place. Takes no room when there are none.
class ReviewHintList final : public QWidget {
    Q_OBJECT

public:
    explicit ReviewHintList(QWidget* parent);

    /// note 說明少了什麼，例如還沒檢查完 / note says what is missing, such as a check that has not finished.
    void setHints(const QString& path, const QList<ReviewHint>& hints, const QString& note);
    int count() const { return static_cast<int>(hints_.size()); }
    int current() const;
    bool listHasFocus() const;
    /// 選取並送出 activated / Select it and emit activated.
    void activate(int index);

signals:
    void activated(const je::ReviewHint& hint);

private:
    QListWidget* list_;
    QLabel* note_;
    QString path_;
    QList<ReviewHint> hints_;
};

}  // namespace je
