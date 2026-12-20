#pragma once

#include "core/DataView.h"

#include <QAbstractTableModel>
#include <QColor>
#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

class QCheckBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTabWidget;
class QTableView;

namespace je {

/// 資料檢視的表格：總列數先知道，列在捲到畫面上時才一頁一頁要來；記憶體裡只留有限的列。
/// The Data View's table model: the total row count is known up front, rows are fetched page by page as
/// they scroll into view, and only a bounded number of rows stays in memory.
class DataTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    /// 一次能捲動的列數；更多的列用「從第幾列」切換 / Rows one can scroll through; beyond that, "From row" moves the window.
    static constexpr qint64 kMaxViewRows = 100000;

    explicit DataTableModel(QObject* parent = nullptr);

    /// 第一個視窗：欄位標題、總列數與它帶來的列；rowOffset 是第 0 列在資料裡的位置。
    /// The first window: headers, total rows and the rows it brought; rowOffset is where row 0 sits in the data.
    void reset(const DataWindow& window, qint64 rowOffset);
    void clear();
    /// 從畫面第 first 列開始的回覆 / An answer for the rows starting at view row first.
    void addRows(qint64 first, const DataWindow& window);
    /// 要求失敗：不再自動要列，直到下次 reset / A request failed: stop asking for rows until the next reset.
    void failRows();
    void setNumberFormat(const std::optional<NumberFormat>& format);
    void setColored(bool colored);
    void setBaseColor(const QColor& base);
    qsizetype loadedRows() const { return loaded_.size(); }
    const QList<DataColumn>& columns() const { return columns_; }

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

signals:
    /// 畫面需要從 first 開始的列 / The view needs the rows starting at first.
    void rowsNeeded(qint64 first);

private:
    struct Row {
        QString label;
        QList<DataCell> cells;
    };

    void requestRow(qint64 row) const;
    void storeRows(qint64 first, const DataWindow& window);
    QVariant cellData(const DataCell& cell, int column, int role) const;
    QColor heatColor(double fraction) const;

    QList<DataColumn> columns_;
    qint64 rows_ = 0;
    QHash<qint64, Row> loaded_;
    /// 已送出、還沒回來的範圍 [first, last) / Requested ranges [first, last) still in flight.
    mutable QList<std::pair<qint64, qint64>> inFlight_;
    bool failed_ = false;
    std::optional<NumberFormat> format_;
    bool colored_ = false;
    QColor base_;
};

/// 資料檢視的一個分頁：一個變數的表格、形狀、切片、浮點數格式與 Colored 熱度圖。
/// One Data View tab: a variable's table, shape, slice, float format and the Colored heat map.
class DataViewPage : public QWidget {
    Q_OBJECT

public:
    using Handler = std::function<void(const DataWindow& window)>;
    /// 取一個視窗；context 消失後不能再呼叫 handler / Fetch one window; handler must not run once context is gone.
    using Fetcher = std::function<void(const DataRequest& request, QObject* context, Handler handler)>;

    struct Source {
        QString title;
        Fetcher fetch;
        /// 誰提供資料（主控台頁或除錯面板），只用來比對：同來源同名的分頁會重用。
        /// Who provides the data (a console page or the debug panel), compared only: a tab with the same owner
        /// and title is reused.
        const QObject* owner = nullptr;
        qint64 columnLimit = data_view::kConsoleColumns;
        qint64 maxChars = 0;
    };

    explicit DataViewPage(QWidget* parent = nullptr);

    void setSource(Source source);
    const Source& source() const { return source_; }
    /// 從頭載入：資料可能變了 / Load from the start, as the data may have changed.
    void reload();
    /// 來源變更訊號的連線，換來源時斷開 / A connection to the source's change signal, cut when the source changes.
    void addSourceConnection(const QMetaObject::Connection& connection);
    DataTableModel* model() const { return model_; }
    QTableView* table() const { return table_; }
    QString errorText() const;

protected:
    void changeEvent(QEvent* event) override;

private:
    QWidget* createBar();
    QWidget* createSliceBox(QWidget* parent);
    void createTable();
    void request(qint64 first, bool header);
    void applyHeader(const DataWindow& window);
    void applyRows(qint64 first, const DataWindow& window);
    void showError(const QString& text);
    void updateSlice(const DataWindow& window);
    void updateOffsets(const DataWindow& window);
    void applyFormat();
    void refreshColors();
    void copySelection() const;

    Source source_;
    DataTableModel* model_;
    QTableView* table_ = nullptr;
    QLabel* shape_ = nullptr;
    QLabel* error_ = nullptr;
    QLineEdit* format_ = nullptr;
    QCheckBox* colored_ = nullptr;
    QWidget* sliceBox_ = nullptr;
    QHBoxLayout* sliceLayout_ = nullptr;
    QList<QSpinBox*> sliceSpins_;
    QSpinBox* firstRow_ = nullptr;
    QSpinBox* firstColumn_ = nullptr;
    QList<QMetaObject::Connection> connections_;
    QList<qint64> slice_;
    qint64 rowOffset_ = 0;
    qint64 columnOffset_ = 0;
    qint64 totalRows_ = -1;
    qint64 totalColumns_ = -1;
    quint64 generation_ = 0;
    bool sized_ = false;
};

/// 資料檢視工具視窗（PyCharm 的 Data View）：每個變數一個分頁。
/// The Data View tool window (PyCharm's Data View): one tab per variable.
class DataViewPanel : public QWidget {
    Q_OBJECT

public:
    explicit DataViewPanel(QWidget* parent = nullptr);

    /// 開啟（或重用同來源同名的）分頁並載入 / Open, or reuse, the tab for this source and load it.
    DataViewPage* open(const DataViewPage::Source& source);
    QTabWidget* tabs() const { return tabs_; }

    /// anchor 所在主視窗的資料檢視工具視窗；第一次用時建立，並顯示出來。
    /// The Data View tool window of anchor's main window, created on first use, and shown.
    static DataViewPanel* forWindow(QWidget* anchor);
    /// 變數選單的動作文字（View as DataFrame / View as Array）；不能檢視時是空字串。
    /// The variable menu's action text (View as DataFrame / View as Array); empty when it cannot be viewed.
    static QString actionText(const QString& typeName, const QString& valuePreview);

private:
    QTabWidget* tabs_;
};

}  // namespace je
