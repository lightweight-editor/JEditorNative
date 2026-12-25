#pragma once

#include "core/AgentUsage.h"

#include <QString>
#include <QWidget>

#include <atomic>
#include <memory>

class QComboBox;
class QLabel;
class QLayout;
class QTimer;
class QToolButton;
class QTreeWidget;
class QVBoxLayout;

namespace je {

/// 「$1.23」；價格不全時後面加上 +，完全不知道時說不知道 / "$1.23", with a + when some prices are missing, or a word when none is known.
QString costText(const UsageTotal& total);
QString usageDetails(const UsageTotal& total);

/// 代理用掉的 token、估計花費與訂閱額度，全部來自代理自己留在這台電腦的紀錄。只在看得到時才讀，關掉就把資料放掉。
/// The tokens that agents used, the estimated cost and the subscription's limits, all from the logs the agents keep on this computer.
/// It reads only while it can be seen and lets go of the data when hidden.
class AgentUsageView final : public QWidget {
    Q_OBJECT

public:
    explicit AgentUsageView(QString configFolder, QWidget* parent = nullptr);
    ~AgentUsageView() override;

    void setProject(const QString& root);
    void refresh();
    /// 這些對話不管多久以前開始都要算 / These conversations count from their beginning, however long ago that was.
    void setConversations(const QSet<QString>& conversations);
    /// 這段對話到目前為止的用量，還沒讀到時是空的 / What this conversation used so far, empty until its log has been read.
    UsageTotal conversation(const QString& id) const { return totals_.value(id); }

signals:
    void updated();
    /// 使用者想看 Claude Code 的額度 / The user wants to see Claude Code's limits.
    void claudeLimitsRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    /// 只有工作執行緒會碰 / Touched by the worker only.
    struct Books {
        UsageLedger ledger;
        bool loaded = false;
    };

    QLayout* createFilters();
    void createList();
    void rangeChanged();
    QDate from() const;
    void take(const UsageReport& report);
    void showUsage();
    void showLimits();

    QString configFolder_;
    UsageFolders folders_;
    QString project_;
    std::shared_ptr<Books> books_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    UsageReport report_;
    QSet<QString> conversations_;
    QHash<QString, UsageTotal> totals_;
    bool again_ = false;
    QTimer* timer_;
    QComboBox* range_;
    QComboBox* scope_;
    QComboBox* group_;
    QLabel* total_;
    QLabel* progress_;
    QTreeWidget* list_;
    QWidget* limits_;
    QVBoxLayout* limitRows_;
    QToolButton* claudeLimits_;
};

}  // namespace je
