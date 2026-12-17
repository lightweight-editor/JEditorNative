#pragma once

#include "core/ChartData.h"

#include <QWidget>

#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QStackedWidget;
class QTableView;

namespace je {

class ChartView;
class ChartTableModel;

class ChartPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ChartPanel(QWidget* parent = nullptr);
    ~ChartPanel() override;

    void loadText(const QString& title, const QString& text, qsizetype start = 0, qsizetype length = -1);
    void loadFile(const QString& path);
    void browse();
    void clear();

signals:
    void editorRequested();

private:
    void createTools();
    void load(const QString& title, std::function<ChartTable(const std::atomic_bool&)> read);
    void chooseAxes();
    void draw();
    void present(ChartSeries series);
    void showMessage(const QString& text);
    void save();
    std::shared_ptr<std::atomic_bool> nextRequest();

    QStackedWidget* pages_;
    QLabel* message_;
    QLabel* status_;
    ChartView* chart_;
    QTableView* table_;
    ChartTableModel* data_;
    QComboBox* x_;
    QComboBox* y_;
    QComboBox* style_;
    QAction* toggle_ = nullptr;
    QAction* save_ = nullptr;
    QString title_;
    std::shared_ptr<std::atomic_bool> request_;
};

}  // namespace je
