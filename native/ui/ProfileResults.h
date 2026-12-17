#pragma once

#include "core/ProfileQuery.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTableView;
class QToolButton;

namespace je {

class ChartView;
class ProfileModel;

class ProfileResults final : public QWidget {
    Q_OBJECT

public:
    explicit ProfileResults(const ProfileReport& report, QWidget* parent = nullptr);

signals:
    void sourceRequested(const QString& path, int line);

private:
    void createTools();
    void connectTables();
    void refresh();
    void publish();
    void details();
    void drillInto(int index);
    void reveal(int index);
    void openSource();

    const ProfileReport report_;
    QLineEdit* filter_;
    QCheckBox* project_;
    QComboBox* mode_;
    QToolButton* back_;
    QToolButton* source_;
    QTableView* table_;
    ProfileModel* functions_;
    QStackedWidget* detail_;
    QTableView* links_;
    ProfileModel* related_;
    ChartView* chart_;
    QLabel* empty_;
    int focus_ = -1;
    QList<int> history_;
};

}  // namespace je
