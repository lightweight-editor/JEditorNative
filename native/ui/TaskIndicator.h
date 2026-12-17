#pragma once

#include <QMap>
#include <QToolButton>

class QLabel;
class QMenu;
class QProgressBar;
class QWidgetAction;

namespace je {

class TaskIndicator final : public QToolButton {
    Q_OBJECT

public:
    explicit TaskIndicator(QWidget* parent = nullptr);

private:
    struct Row {
        QWidgetAction* action;
        QLabel* label;
        QProgressBar* progress;
        QToolButton* cancel;
    };
    Row addRow(quint64 id, const QString& title);
    void refresh();

    QMenu* popup_;
    QMap<quint64, Row> rows_;
};

}  // namespace je
