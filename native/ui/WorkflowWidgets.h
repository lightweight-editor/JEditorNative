#pragma once

#include "core/WorkerPools.h"
#include "ui/UiMetrics.h"

#include <QFutureWatcher>
#include <QTabWidget>
#include <QtConcurrentRun>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QTableWidget;

namespace je::workflowUi {

QLabel* note(const QString& text = {});
QLineEdit* line(const QString& name, const QString& label);
QPushButton* action(const QString& text, const QString& name);
QPlainTextEdit* view(const QString& name, const QString& label);
QWidget* scrollable(QWidget* page);
QTableWidget* pairs(const QString& name, const QString& label);
void appendPair(QTableWidget* table, const QString& key, const QString& value);
bool confirm(QWidget* parent, const QString& text);
QThreadPool* filePool();

template<typename Work, typename Done>
void background(QObject* owner, Work work, Done done) {
    using Result = std::invoke_result_t<Work>;
    auto* job = new QFutureWatcher<Result>(owner);
    QObject::connect(job, &QFutureWatcher<Result>::finished, owner, [job, done = std::move(done)] {
        job->deleteLater();
        done(job->result());
    });
    job->setFuture(QtConcurrent::run(filePool(), std::move(work)));
}

// 窄視窗把左側清單移成第一個分頁，保留選取與輸入內容。
// Keep the same list on a separate tab at narrow widths so selection and edits survive resizing.
class Panes final : public QWidget {
public:
    Panes(QWidget* list, const QString& title, const QString& name);
    QTabWidget* tabs() const { return tabs_; }
    void showList();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    QWidget* list_;
    QString title_;
    QTabWidget* tabs_;
    QSplitter* split_;
    bool first_ = true;
};

}  // namespace je::workflowUi
