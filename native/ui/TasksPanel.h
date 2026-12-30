#pragma once

#include "core/TaskTracker.h"

#include <QPointer>
#include <QWidget>

class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QSplitter;
class QTableView;
class QToolBar;
class QTreeWidget;

namespace je {

class FileIndex;
class TimeEntries;

class TasksPanel final : public QWidget {
    Q_OBJECT

public:
    TasksPanel(FileIndex* index, std::function<NavigationPoint()> currentPlace, QWidget* parent);
    void selectRunningTask();

signals:
    void locationRequested(const QString& path, int line, int column);
    void timerUpdated(const QString& label, const QString& title);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    static QStringList statuses();
    QToolBar* makeToolbar();
    QWidget* makeList();
    QWidget* makeEntries();
    void setProject(const QString& root);
    void rebuild();
    void filter();
    void showSelection();
    void updateTime();
    void updateActions();
    const ProjectTask* selected() const;
    QString selectedEntry() const;
    void selectAfterChange(const QString& id);
    void setMessage(const QString& text);

    void trackDialog(QDialog* dialog);
    void editTask(bool create);
    void addTime();
    void remove(bool entry);
    void exportTime();

    TaskTracker* tracker_;
    std::function<NavigationPoint()> currentPlace_;
    QString nextSelection_;
    QPointer<QDialog> dialog_;
    QLineEdit* filter_ = nullptr;
    QComboBox* status_ = nullptr;
    QLabel* total_ = nullptr;
    QLabel* details_ = nullptr;
    QLabel* notice_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QTableView* time_ = nullptr;
    TimeEntries* entries_ = nullptr;
    QAction* create_ = nullptr;
    QAction* edit_ = nullptr;
    QAction* toggle_ = nullptr;
    QAction* manual_ = nullptr;
    QAction* capture_ = nullptr;
    QAction* restore_ = nullptr;
    QAction* export_ = nullptr;
    QAction* reload_ = nullptr;
    QAction* removeTask_ = nullptr;
    QAction* removeTime_ = nullptr;
};

}  // namespace je
