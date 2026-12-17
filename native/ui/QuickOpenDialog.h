#pragma once

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

class QLineEdit;
class QLabel;
class QTabBar;
class QListWidget;
class QTimer;

namespace je {

/// 快速清單的一個項目 / One entry of the quick list.
struct QuickItem {
    QString text;
    QString detail;
    QVariant data;
    bool file = false;
};

/// 以模糊比對篩選的快速清單：前往檔案、檔案結構、最近檔案、尋找動作都用它。
/// A fuzzy-filtered quick list, used by Go to File, File Structure, Recent Files and Find Action.
class QuickOpenDialog : public QDialog {
    Q_OBJECT

public:
    static constexpr int kVisibleLimit = 300;

    QuickOpenDialog(QWidget* parent, const QString& placeholder);

    void setItems(QList<QuickItem> items);
    /// 篩選時保持原本的順序（例如依行號排列的符號）/ Keep the original order while filtering (symbols by line, say).
    void setKeepOrder(bool keep) { keepOrder_ = keep; }
    void popup();

    /// 上方的分頁（例如 Search Everywhere 的 All／Files／Symbols／Actions），Tab 鍵切換。
    /// Tabs along the top (Search Everywhere's All/Files/Symbols/Actions, say), switched with Tab.
    void setTabs(const QStringList& names);
    int currentTab() const;
    QString query() const;
    /// 篩選時不改變目前選的項目以外的東西：伺服器結果陸續到時用 / Replace the items, keeping the typed text.
    void replaceItems(QList<QuickItem> items);

signals:
    void chosen(const QVariant& data);
    /// 用 Shift+Enter 選的（在分割群組開）；沒有人接時當成一般的選擇 / Chosen with Shift+Enter (open in a split).
    void chosenAlternate(const QVariant& data);
    /// 輸入的文字停下來之後 / After the typed text settles.
    void queryChanged(const QString& query);
    void tabChanged(int index);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void applyFilter();
    void accept() override;

    QTabBar* tabs_ = nullptr;
    QLineEdit* input_;
    QListWidget* list_;
    QTimer* filterTimer_;
    QLabel* count_;
    QLabel* splitHint_;
    QList<QuickItem> items_;
    QStringList texts_;
    bool hasFiles_ = false;
    bool keepOrder_ = false;
    bool alternate_ = false;
    QString lastQuery_;
};

}  // namespace je
