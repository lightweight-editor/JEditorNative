#pragma once

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

class QLineEdit;
class QListWidget;
class QTimer;

namespace je {

/// 快速清單的一個項目 / One entry of the quick list.
struct QuickItem {
    QString text;
    QString detail;
    QVariant data;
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

signals:
    void chosen(const QVariant& data);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void applyFilter();
    void accept() override;

    QLineEdit* input_;
    QListWidget* list_;
    QTimer* filterTimer_;
    QList<QuickItem> items_;
    QStringList texts_;
    bool keepOrder_ = false;
};

}  // namespace je
