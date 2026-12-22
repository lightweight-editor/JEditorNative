#pragma once

#include "ui/Icons.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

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
    /// 名稱前面的圖示；檔案依檔名決定 / The icon before the name; files get theirs from the file name.
    std::optional<IconId> icon;
};

/// keyAt 只捕捉不可變資料，可在工作執行緒呼叫。itemAt 在 GUI 執行緒只建立可見的結果。
/// keyAt captures immutable values only and can run on a worker. itemAt builds visible hits on the GUI thread.
struct QuickSource {
    int count;
    bool hasFiles;
    std::function<std::optional<QString>(int index, bool filesOnly)> keyAt;
    std::function<QuickItem(int index)> itemAt;

    static QuickSource fromItems(const QList<QuickItem>& items);
};

/// 以模糊比對篩選的快速清單：前往檔案、檔案結構、最近檔案、尋找動作都用它。
/// A fuzzy-filtered quick list, used by Go to File, File Structure, Recent Files and Find Action.
class QuickOpenDialog : public QDialog {
    Q_OBJECT

public:
    static constexpr int kVisibleLimit = 300;

    QuickOpenDialog(QWidget* parent, const QString& placeholder);

    ~QuickOpenDialog() override;

    void setSource(QuickSource source);
    void setItems(QList<QuickItem> items);
    /// 查詢結果只能取代發出請求時那次輸入，改字時回到本機索引。
    /// Apply remote results to their originating query only. Editing returns to the local index.
    quint64 queryRevision() const { return queryRevision_; }
    void setQuerySource(quint64 revision, QuickSource source);
    /// 篩選時保持原本的順序（例如依行號排列的符號）/ Keep the original order while filtering (symbols by line, say).
    void setKeepOrder(bool keep) { keepOrder_ = keep; }
    void popup();

    /// 上方的分頁（例如 Search Everywhere 的 All／Files／Symbols／Actions），Tab 鍵切換。
    /// Tabs along the top (Search Everywhere's All/Files/Symbols/Actions, say), switched with Tab.
    void setTabs(const QStringList& names);
    int currentTab() const;
    QString query() const;

signals:
    void chosen(const QVariant& data);
    /// 用 Shift+Enter 選的（在分割群組開）；沒有人接時當成一般的選擇 / Chosen with Shift+Enter (open in a split).
    void chosenAlternate(const QVariant& data);
    /// 輸入的文字停下來之後 / After the typed text settles.
    void queryChanged(const QString& query);
    void tabChanged(int index);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    QLineEdit* queryEditor() const { return input_; }
    QTabBar* tabBar() const { return tabs_; }
    /// 進入下層時保留清單，最後的選擇才關閉 / Descend into a group without closing the picker.
    virtual bool enterGroup(const QVariant&) { return false; }

private:
    void createLayout(const QString& placeholder);
    QWidget* createFooter();
    const QuickSource& currentSource() const { return querySource_ ? *querySource_ : source_; }
    void invalidateResults();
    void applyFilter();
    void showResults(const QList<int>& indices);
    void done(int result) override;
    void accept() override;

    QTabBar* tabs_ = nullptr;
    QLineEdit* input_;
    QListWidget* list_;
    QTimer* filterTimer_;
    QLabel* count_;
    QLabel* splitHint_;
    QuickSource source_{};
    std::optional<QuickSource> querySource_;
    quint64 queryRevision_ = 0;
    std::shared_ptr<std::atomic_bool> cancel_;
    bool acceptWhenReady_ = false;
    bool keepOrder_ = false;
    bool alternate_ = false;
    quint64 issuedRevision_ = 0;
};

}  // namespace je
